#include "stdafx.h"
#include "script.h"
#include "common.h"
#include "window.h"

#include "Input/pad_thread.h"
#include "Utilities/StrUtil.h"

#include <array>
#include <atomic>
#include <csignal>
#include <map>
#include <thread>
#include <sys/syscall.h>
#include <unistd.h>

LOG_CHANNEL(pogue_log, "POGUE");

namespace
{
	struct Step
	{
		u64 turn;
		std::vector<std::string> words;
	};
	std::vector<Step> s_steps;
	usz s_next = 0;
	u64 s_start = 0;
	bool s_active = false;
	ScriptHost s_host;
	std::multimap<u64, std::function<void()>> s_later;
	std::string s_follow; // a file whose new lines are done as they come
	usz s_followed = 0;

	struct VirtualPad
	{
		SDL_JoystickID id = 0;
		SDL_Joystick* joystick = nullptr;
	};
	std::array<VirtualPad, 7> s_pads;

	const std::map<std::string, int> button_names = {
		{"cross", SDL_GAMEPAD_BUTTON_SOUTH}, {"circle", SDL_GAMEPAD_BUTTON_EAST}, {"square", SDL_GAMEPAD_BUTTON_WEST}, {"triangle", SDL_GAMEPAD_BUTTON_NORTH},
		{"select", SDL_GAMEPAD_BUTTON_BACK}, {"start", SDL_GAMEPAD_BUTTON_START}, {"guide", SDL_GAMEPAD_BUTTON_GUIDE}, {"l1", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
		{"r1", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER}, {"l3", SDL_GAMEPAD_BUTTON_LEFT_STICK}, {"r3", SDL_GAMEPAD_BUTTON_RIGHT_STICK}, {"up", SDL_GAMEPAD_BUTTON_DPAD_UP},
		{"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT}, {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT}};
	const std::map<std::string, int> axis_names = {{"lx", SDL_GAMEPAD_AXIS_LEFTX}, {"ly", SDL_GAMEPAD_AXIS_LEFTY}, {"rx", SDL_GAMEPAD_AXIS_RIGHTX}, {"ry", SDL_GAMEPAD_AXIS_RIGHTY},
		{"l2", SDL_GAMEPAD_AXIS_LEFT_TRIGGER}, {"r2", SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}};

	int number_of(void* pad)
	{
		return static_cast<int>(static_cast<VirtualPad*>(pad) - s_pads.data()) + 1;
	}

	void plug_one(VirtualPad& pad)
	{
		if (pad.id)
			return;
		SDL_VirtualJoystickDesc about;
		SDL_INIT_INTERFACE(&about);
		about.type = SDL_JOYSTICK_TYPE_GAMEPAD;
		about.naxes = SDL_GAMEPAD_AXIS_COUNT;
		about.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
		about.name = "Test controller";
		about.userdata = &pad;
		about.Rumble = [](void* pad, Uint16 low, Uint16 high)
		{
			pogue_log.notice("Test controller %d: shakes %d %d", number_of(pad), low, high);
			return true;
		};
		about.SetPlayerIndex = [](void* pad, int player)
		{
			pogue_log.notice("Test controller %d: light %d", number_of(pad), player + 1);
		};
		pad.id = SDL_AttachVirtualJoystick(&about);
		pad.joystick = SDL_OpenJoystick(pad.id);
		// A trigger that isn't pressed is at its lowest
		SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
		SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
	}

	void unplug_one(VirtualPad& pad)
	{
		if (!pad.id)
			return;
		SDL_CloseJoystick(pad.joystick);
		SDL_DetachVirtualJoystick(pad.id);
		pad = {};
	}

	void plug(int count)
	{
		for (int i = 0; i < static_cast<int>(s_pads.size()); i++)
			i < count ? plug_one(s_pads[i]) : unplug_one(s_pads[i]);
	}

	// plug NUMBER [SERIAL|- [PLACE]]
	void plug(const std::vector<std::string>& w)
	{
		VirtualPad& pad = s_pads[std::atoi(w[1].c_str()) - 1];
		plug_one(pad);
		set_origin(pad.id, {w.size() > 2 && w[2] != "-" ? w[2] : "", w.size() > 3 ? w[3] : ""});
	}

	// What the game gets, and which of the test's controllers were opened to read them
	void input()
	{
		std::string text;
		if (const auto pads = pad::get_pad_thread(true))
		{
			std::lock_guard lock(pad::g_pad_mutex);
			for (usz i = 0; i < pads->GetPads().size(); i++)
			{
				const Pad& pad = *pads->GetPads()[i];
				if (!pad.is_connected())
					continue;
				text += fmt::format("%splayer %d:", text.empty() ? "" : ", ", i + 1);
				for (usz k = 0; k < pad.m_buttons.size(); k++)
					if (pad.m_buttons[k].m_pressed)
						text += " " + std::to_string(k);
				for (const AnalogStick& stick : pad.m_sticks)
					text += fmt::format(" %d", stick.m_value);
			}
		}
		text += "; open:";
		for (VirtualPad& pad : s_pads)
			if (pad.id && SDL_GetGamepadFromID(pad.id))
				text += " " + std::to_string(number_of(&pad));
		pogue_log.notice("Input: %s", text);
	}

	void hold(std::string name, bool down, f64 value)
	{
		usz which = 0;
		if (name.size() > 2 && name[1] == ':')
		{
			which = name[0] - '1';
			name.erase(0, 2);
		}
		if (which >= s_pads.size() || !s_pads[which].joystick)
			return;
		SDL_Joystick* joystick = s_pads[which].joystick;
		if (const auto button = button_names.find(name); button != button_names.end())
			SDL_SetJoystickVirtualButton(joystick, button->second, down);
		else if (const auto axis = axis_names.find(name); axis != axis_names.end())
		{
			const bool trigger = axis->second >= SDL_GAMEPAD_AXIS_LEFT_TRIGGER;
			const f64 to = down ? value : 0;
			SDL_SetJoystickVirtualAxis(joystick, axis->second, static_cast<s16>(trigger ? to * 65535 - 32768 : to * 32767));
		}
	}

	void key(const std::string& name, bool down)
	{
		SDL_Event event{};
		event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
		event.key.windowID = SDL_GetWindowID(window::sdl());
		event.key.scancode = SDL_GetScancodeFromName(fmt::replace_all(name, "_", " ").c_str());
		event.key.key = SDL_GetKeyFromScancode(event.key.scancode, SDL_KMOD_NONE, false);
		event.key.down = down;
		SDL_PushEvent(&event);
	}

	// Changes a file of the data folder as RPCS3 and games do: file WHAT PATH [TEXT|OTHER-PATH]
	void file(const std::string& what, const std::string& path, const std::string& more)
	{
		const std::string other = data_folder() + "/" + more;
		const auto put = [&](bs_t<fs::open_mode> mode)
		{
			const fs::file f(path, mode);
			return f && f.write(more.data(), more.size()) == more.size();
		};
		const auto read = [&]
		{
			const fs::file f(path);
			return f && f.to_string() == more;
		};
		const auto replace = [&]
		{
			fs::pending_file f(path);
			return f.file && f.file.write(more.data(), more.size()) == more.size() && f.commit();
		};
		const bool done = what == "write" ? put(fs::write) : what == "create" ? put(fs::write + fs::create) : what == "rewrite" ? put(fs::rewrite) :
			what == "append" ? put(fs::write + fs::append) : what == "new" ? put(fs::write + fs::create + fs::excl) : what == "read" ? read() :
			what == "replace" ? replace() : what == "truncate" ? fs::truncate_file(path, std::atoi(more.c_str())) : what == "times" ? fs::utime(path, 1, 1) :
			what == "remove" ? fs::remove_file(path) : what == "folder" ? fs::create_dir(path) : what == "remove-folder" ? fs::remove_dir(path) :
			what == "remove-all" ? fs::remove_all(path) : what == "rename" ? fs::rename(path, other, true) : what == "copy" ? fs::copy_file(path, other, true) : false;
		pogue_log.notice("File: %s %s %s: %s", what, path.substr(data_folder().size() + 1), more, done ? "done" : fmt::format("%s", fs::g_tls_error));
	}

	std::atomic<u64> s_stuck_for = 0; // in milliseconds; 0: for good

	// A part of the program gets stuck: a thread whose name begins with this, or the main one
	void hang(const std::string& what, int milliseconds)
	{
		s_stuck_for = milliseconds;
		struct sigaction stuck{};
		stuck.sa_handler = [](int)
		{
			const u64 start = SDL_GetTicks();
			while (!s_stuck_for || SDL_GetTicks() - start < s_stuck_for) {}
		};
		::sigaction(SIGUSR2, &stuck, nullptr);
		pogue_log.notice("Stuck: %s", what);
		if (what == "main")
			::raise(SIGUSR2);
		const std::string name = what == "rsx" ? "rsx::thread" : fmt::to_upper(what) + "[";
		for (auto&& entry : fs::dir("/proc/self/task"))
			if (const fs::file file("/proc/self/task/" + entry.name + "/comm"); file)
			{
				char comm[32]{};
				file.read(comm, sizeof(comm) - 1);
				if (std::string_view(comm).starts_with(name))
				{
					::syscall(SYS_tgkill, ::getpid(), std::atoi(entry.name.c_str()), SIGUSR2);
					return;
				}
			}
		pogue_log.error("There is no %s to get stuck", what);
	}

	// What a player does to end the game, also while the main thread is stuck: term, close, button (the title bar's) or menu.
	// open: only opens the menu, with the keyboard; pad: with the first controller
	void later(const std::string& what, int milliseconds)
	{
		std::thread([what, milliseconds, window = window::sdl()]
		{
			const auto wait = [](int time) { std::this_thread::sleep_for(std::chrono::milliseconds(time)); };
			const auto tap = [&](SDL_Scancode code, SDL_Keymod mod = SDL_KMOD_NONE)
			{
				for (const bool down : {true, false})
				{
					SDL_Event event{};
					event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
					event.key.windowID = SDL_GetWindowID(window);
					event.key.scancode = code;
					event.key.key = SDL_GetKeyFromScancode(code, mod, false);
					event.key.mod = mod;
					event.key.down = down;
					SDL_PushEvent(&event);
				}
				wait(200);
			};
			wait(milliseconds);
			if (what == "pad")
			{
				pogue_log.notice("Now: pad");
				for (const bool down : {true, false})
				{
					hold("select", down, 1);
					hold("circle", down, 1);
					wait(200);
				}
				return;
			}
			if (what == "menu" || what == "open")
			{
				if (what == "open")
					pogue_log.notice("Now: open");
				key("Left_Shift", true);
				tap(SDL_SCANCODE_ESCAPE, SDL_KMOD_LSHIFT);
				key("Left_Shift", false);
				if (what == "open")
					return;
				wait(500);
				for (int i = 0; i < 4; i++)
					tap(SDL_SCANCODE_DOWN);
				tap(SDL_SCANCODE_RETURN);
				wait(300);
				tap(SDL_SCANCODE_DOWN);
			}
			pogue_log.notice("Now: %s", what);
			SDL_Event event{};
			if (what == "term")
				::kill(::getpid(), SIGTERM);
			else if (what == "menu")
				tap(SDL_SCANCODE_RETURN);
			else if (what == "close")
			{
				event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
				event.window.windowID = SDL_GetWindowID(window);
				SDL_PushEvent(&event);
			}
			else if (what == "button")
			{
				int width = 0, height = 0;
				SDL_GetWindowSize(window, &width, &height);
				for (const bool down : {true, false})
				{
					event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
					event.button.windowID = SDL_GetWindowID(window);
					event.button.button = SDL_BUTTON_LEFT;
					event.button.down = down;
					event.button.x = static_cast<f32>(width - 10);
					event.button.y = 10;
					SDL_PushEvent(&event);
				}
			}
		}).detach();
	}

	bool known_button(const std::string& name)
	{
		const std::string plain = name.size() > 2 && name[1] == ':' && name[0] >= '1' && name[0] <= '7' ? name.substr(2) : name;
		return button_names.contains(plain) || axis_names.contains(plain);
	}

	int number(const std::vector<std::string>& words, usz at, int otherwise)
	{
		return words.size() > at ? std::atoi(words[at].c_str()) : otherwise;
	}

	void run(const std::vector<std::string>& w, u64 now)
	{
		const std::string& what = w[0];
		if (what == "press")
		{
			hold(w[1], true, 1);
			s_later.emplace(now + number(w, 2, 6), [name = w[1]] { hold(name, false, 0); });
		}
		else if (what == "hold")
			hold(w[1], true, w.size() > 2 ? std::atof(w[2].c_str()) : 1);
		else if (what == "release")
			hold(w[1], false, 0);
		else if (what == "repeat")
		{
			for (int i = 0; i < number(w, 3, 1); i++)
			{
				const u64 at = now + u64(i) * number(w, 2, 60);
				s_later.emplace(at, [name = w[1]] { hold(name, true, 1); });
				s_later.emplace(at + 6, [name = w[1]] { hold(name, false, 0); });
			}
		}
		else if (what == "key")
		{
			key(w[1], true);
			s_later.emplace(now + number(w, 2, 6), [name = w[1]] { key(name, false); });
		}
		else if (what == "keydown" || what == "keyup")
			key(w[1], what == "keydown");
		else if (what == "pads")
			plug(number(w, 1, 1));
		else if (what == "unplug")
		{
			unplug_one(s_pads[std::clamp(number(w, 1, 1), 1, 7) - 1]);
		}
		else if (what == "plug")
			plug(w);
		else if (what == "input")
			input();
		else if (what == "shake")
		{
			// As a game does it
			if (const auto pads = pad::get_pad_thread(true))
				pads->SetRumble(0, static_cast<u8>(number(w, 1, 255)), 0);
		}
		else if (what == "file")
			file(w[1], data_folder() + "/" + w[2], w.size() > 3 ? w[3] : "");
		else if (what == "shot")
			s_host.shot(w[1], number(w, 2, 0));
		else if (what == "run")
		{
			std::string command = w[1];
			for (usz i = 2; i < w.size(); i++)
				command += " " + w[i];
			if (::fork() == 0)
			{
				::execl("/bin/sh", "sh", "-c", command.c_str(), nullptr);
				::_exit(127);
			}
		}
		else if (what == "follow")
			s_follow = w[1];
		else if (what == "menu")
			pogue_overlay_open(window::overlay());
		else if (what == "report")
			s_host.report();
		else if (what == "term")
			::kill(::getpid(), SIGTERM);
		else if (what == "hang")
			hang(w[1], number(w, 2, 0));
		else if (what == "later")
			later(w[2], std::atoi(w[1].c_str()));
		else if (what == "xerror")
			window::x_error();
		else if (what == "crash")
			std::abort();
		else if (what == "quit")
			s_host.quit();
	}

	// A line of the script. Its turn, or after the line before with a "+"; gives when that is
	u64 understand(const std::string& line, u64 last)
	{
		static const std::map<std::string, usz> commands = {{"press", 2}, {"hold", 2}, {"release", 2}, {"repeat", 4}, {"key", 2}, {"keydown", 2}, {"keyup", 2}, {"pads", 2}, {"unplug", 1}, {"plug", 2}, {"input", 1}, {"shake", 1}, {"file", 3},
			{"shot", 2}, {"run", 2}, {"follow", 2}, {"menu", 1}, {"report", 1}, {"term", 1}, {"hang", 2}, {"later", 3}, {"xerror", 1}, {"crash", 1}, {"quit", 1}};
		std::vector<std::string> words = fmt::split(line.substr(0, line.find('#')), {" ", "\t", "\r"});
		if (words.empty())
			return last;
		const bool after = words[0][0] == '+';
		const u64 number = std::strtoull(words[0].c_str() + after, nullptr, 10);
		words.erase(words.begin());
		const auto known = words.empty() ? commands.end() : commands.find(words[0]);
		if (known == commands.end() || words.size() < known->second || (known->second > 1 && (words[0] == "press" || words[0] == "hold" || words[0] == "release" || words[0] == "repeat") && !known_button(words[1])))
			fail("bad-script", "not understood: " + line);
		if (words[0] == "plug" && (words[1].size() != 1 || words[1][0] < '1' || words[1][0] > '7'))
			fail("bad-script", "not understood: " + line);
		last = after ? last + number : number;
		// What is plugged in at the start is there before the game
		if (last == 0 && words[0] == "pads")
			plug(std::atoi(words[1].c_str()));
		else if (last == 0 && words[0] == "plug")
			plug(words);
		else if (last == 0 && words[0] == "later")
			later(words[2], std::atoi(words[1].c_str())); // from now, before the game runs
		else
			s_steps.push_back({last, std::move(words)});
		return last;
	}
}

void script::open(ScriptHost host)
{
	const char* path = std::getenv("PS3_POGUE_SCRIPT");
	if (!path || !*path)
		return;
	const fs::file file(path);
	if (!file)
		fail("bad-script", path + " can't be read"s);
	s_host = std::move(host);
	s_active = true;

	u64 last = 0;
	for (const std::string& line : fmt::split(file.to_string(), {"\n"}))
		last = understand(line, last);
	std::stable_sort(s_steps.begin(), s_steps.end(), [](const Step& a, const Step& b) { return a.turn < b.turn; });
}

void script::turn(bool ready)
{
	if (!s_active)
		return;
	const u64 clock = SDL_GetTicks();
	if (!s_start)
	{
		if (!ready)
			return;
		s_start = clock;
	}
	const u64 now = (clock - s_start) * 60 / 1000;
	while (!s_later.empty() && s_later.begin()->first <= now)
	{
		const auto work = std::move(s_later.begin()->second);
		s_later.erase(s_later.begin());
		work();
	}
	if (const fs::file file = s_follow.empty() ? fs::file{} : fs::file{s_follow}; file && file.size() > s_followed)
	{
		const std::string all = file.to_string(), text = all.substr(s_followed, all.find_last_of('\n') + 1 - s_followed);
		s_followed += text.size();
		u64 at = now;
		for (const std::string& line : fmt::split(text, {"\n"}))
			at = understand(line, at);
		std::stable_sort(s_steps.begin() + s_next, s_steps.end(), [](const Step& a, const Step& b) { return a.turn < b.turn; });
	}
	while (s_next < s_steps.size() && s_steps[s_next].turn <= now)
		run(s_steps[s_next++].words, now);
}

bool script::active()
{
	return s_active;
}
