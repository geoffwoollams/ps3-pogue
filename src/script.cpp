#include "stdafx.h"
#include "script.h"
#include "common.h"
#include "window.h"

#include "Utilities/StrUtil.h"

#include <array>
#include <csignal>
#include <map>
#include <unistd.h>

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

	void plug(int count)
	{
		for (int i = 0; i < static_cast<int>(s_pads.size()); i++)
		{
			VirtualPad& pad = s_pads[i];
			if (i < count && !pad.id)
			{
				SDL_VirtualJoystickDesc about;
				SDL_INIT_INTERFACE(&about);
				about.type = SDL_JOYSTICK_TYPE_GAMEPAD;
				about.naxes = SDL_GAMEPAD_AXIS_COUNT;
				about.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
				about.name = "Test controller";
				pad.id = SDL_AttachVirtualJoystick(&about);
				pad.joystick = SDL_OpenJoystick(pad.id);
				// A trigger that isn't pressed is at its lowest
				SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
				SDL_SetJoystickVirtualAxis(pad.joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
			}
			else if (i >= count && pad.id)
			{
				SDL_CloseJoystick(pad.joystick);
				SDL_DetachVirtualJoystick(pad.id);
				pad = {};
			}
		}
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
			if (s_pads[0].id)
			{
				SDL_CloseJoystick(s_pads[0].joystick);
				SDL_DetachVirtualJoystick(s_pads[0].id);
				s_pads[0] = {};
			}
		}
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
		else if (what == "crash")
			std::abort();
		else if (what == "quit")
			s_host.quit();
	}

	// A line of the script. Its turn, or after the line before with a "+"; gives when that is
	u64 understand(const std::string& line, u64 last)
	{
		static const std::map<std::string, usz> commands = {{"press", 2}, {"hold", 2}, {"release", 2}, {"repeat", 4}, {"key", 2}, {"keydown", 2}, {"keyup", 2}, {"pads", 2}, {"unplug", 1},
			{"shot", 2}, {"run", 2}, {"follow", 2}, {"menu", 1}, {"report", 1}, {"term", 1}, {"crash", 1}, {"quit", 1}};
		std::vector<std::string> words = fmt::split(line.substr(0, line.find('#')), {" ", "\t", "\r"});
		if (words.empty())
			return last;
		const bool after = words[0][0] == '+';
		const u64 number = std::strtoull(words[0].c_str() + after, nullptr, 10);
		words.erase(words.begin());
		const auto known = words.empty() ? commands.end() : commands.find(words[0]);
		if (known == commands.end() || words.size() < known->second || (known->second > 1 && (words[0] == "press" || words[0] == "hold" || words[0] == "release" || words[0] == "repeat") && !known_button(words[1])))
			fail("bad-script", "not understood: " + line);
		last = after ? last + number : number;
		// What is plugged in at the start is there before the game
		if (last == 0 && words[0] == "pads")
			plug(std::atoi(words[1].c_str()));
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
