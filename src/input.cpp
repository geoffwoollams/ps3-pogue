#include "stdafx.h"
#include "input.h"
#include "window.h"

#include "Emu/Io/PadHandler.h"
#include "Emu/Cell/timers.hpp"
#include "Emu/System.h"
#include "Emu/system_config.h"
#include "Input/pad_thread.h"
#include "Input/product_info.h"
#include "Utilities/StrUtil.h"
#include "Utilities/Thread.h"

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <tuple>

LOG_CHANNEL(pogue_log, "POGUE");

extern void pad_state_notify_state_change(usz index, u32 state);

namespace pad
{
	atomic_t<pad_thread*> g_pad_thread = nullptr;
	shared_mutex g_pad_mutex;
	std::string g_title_id;
	atomic_t<bool> g_started{false};
	atomic_t<bool> g_reset{false};
	atomic_t<bool> g_enabled{true};
	atomic_t<bool> g_home_menu_requested{false};
}

namespace
{
	constexpr usz players = CELL_PAD_MAX_PORT_NUM;

	// The main thread writes what the players do; the game's thread writes how it shakes
	std::mutex s_mutex;
	std::array<PlayerState, players> s_state;
	std::array<std::vector<SDL_Gamepad*>, players> s_gamepads;
	bool s_rumble = true;

	struct Key
	{
		SDL_Scancode code;
		Control button;
	};
	constexpr Key keys[] = {
		{SDL_SCANCODE_UP, button_up}, {SDL_SCANCODE_DOWN, button_down}, {SDL_SCANCODE_LEFT, button_left}, {SDL_SCANCODE_RIGHT, button_right},
		{SDL_SCANCODE_SPACE, button_cross}, {SDL_SCANCODE_C, button_circle}, {SDL_SCANCODE_R, button_square}, {SDL_SCANCODE_F, button_triangle},
		{SDL_SCANCODE_Q, button_l1}, {SDL_SCANCODE_E, button_r1}, {SDL_SCANCODE_Z, button_l2}, {SDL_SCANCODE_X, button_r2},
		{SDL_SCANCODE_RETURN, button_start}, {SDL_SCANCODE_KP_ENTER, button_start}, {SDL_SCANCODE_TAB, button_select},
		{SDL_SCANCODE_G, button_l3}, {SDL_SCANCODE_H, button_r3},
	};
	struct StickKey
	{
		SDL_Scancode less, more;
		int stick;
	};
	constexpr StickKey stick_keys[] = {{SDL_SCANCODE_A, SDL_SCANCODE_D, 0}, {SDL_SCANCODE_W, SDL_SCANCODE_S, 1}, {SDL_SCANCODE_J, SDL_SCANCODE_L, 2}, {SDL_SCANCODE_I, SDL_SCANCODE_K, 3}};

	constexpr std::pair<SDL_GamepadButton, Control> pad_buttons[] = {
		{SDL_GAMEPAD_BUTTON_SOUTH, button_cross}, {SDL_GAMEPAD_BUTTON_EAST, button_circle}, {SDL_GAMEPAD_BUTTON_WEST, button_square},
		{SDL_GAMEPAD_BUTTON_NORTH, button_triangle}, {SDL_GAMEPAD_BUTTON_BACK, button_select}, {SDL_GAMEPAD_BUTTON_START, button_start},
		{SDL_GAMEPAD_BUTTON_LEFT_STICK, button_l3}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, button_r3},
		{SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, button_l1}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, button_r1},
		{SDL_GAMEPAD_BUTTON_DPAD_UP, button_up}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, button_down}, {SDL_GAMEPAD_BUTTON_DPAD_LEFT, button_left},
		{SDL_GAMEPAD_BUTTON_DPAD_RIGHT, button_right},
	};

	std::string guid(SDL_JoystickID which)
	{
		char text[33]{};
		SDL_GUIDToString(SDL_GetJoystickGUIDForID(which), text, sizeof(text));
		return text;
	}

	// A stick's rest position is never quite the middle
	std::pair<f32, f32> stick(s16 x, s16 y)
	{
		constexpr f32 dead = 0.10f;
		const f32 a = std::max(x / 32767.f, -1.f), b = std::max(y / 32767.f, -1.f), length = std::hypot(a, b);
		if (length <= dead)
			return {0.f, 0.f};
		const f32 scale = (length - dead) / (1.f - dead) / length;
		return {std::clamp(a * scale, -1.f, 1.f), std::clamp(b * scale, -1.f, 1.f)};
	}

	u8 stick_byte(f32 value)
	{
		return static_cast<u8>(std::clamp(std::lround(127.5f + value * 127.5f), 0l, 255l));
	}

	u16 sensor(f32 value)
	{
		return static_cast<u16>(std::clamp(std::lround(value), 0l, 1023l));
	}
}

// ---- which controller is which

namespace
{
	std::map<SDL_JoystickID, Origin> s_origins; // of made-up ones

	std::string line_of(const std::string& path, std::string_view beginning = {})
	{
		// A file of the kernel's: it has no size
		std::ifstream file(path);
		std::string line;
		while (std::getline(file, line))
			if (line.starts_with(beginning))
				return line.substr(beginning.size());
		return {};
	}

	// SDL tells a controller's serial number only once it is open, and opening one can change its lights. The kernel tells it anyway
	Origin origin_of(SDL_JoystickID which)
	{
		if (const auto told = s_origins.find(which); told != s_origins.end())
			return told->second;
		const char* given = SDL_GetGamepadPathForID(which);
		const std::string path = given ? given : "", name = path.substr(path.find_last_of('/') + 1);
		Origin origin;
		std::string folder, socket;
		if (path.starts_with("/dev/input/event"))
		{
			folder = "/sys/class/input/" + name + "/device";
			origin.serial = line_of(folder + "/uniq");
			socket = line_of(folder + "/phys");
		}
		else if (path.starts_with("/dev/hidraw"))
		{
			folder = "/sys/class/hidraw/" + name + "/device";
			origin.serial = line_of(folder + "/uevent", "HID_UNIQ=");
			socket = line_of(folder + "/uevent", "HID_PHYS=");
		}
		else
			return {{}, path};

		// Where it hangs in the tree of devices, without the numbers that count up each time something is plugged in
		if (char* real = ::realpath(folder.c_str(), nullptr))
		{
			for (std::string part : fmt::split(real, {"/"}))
			{
				if (part.starts_with("input"))
					continue;
				if (part.size() > 15 && part[4] == ':' && part[9] == ':' && part[14] == '.') // 0003:054C:0CE6.0007
					part.resize(14);
				else if (part.starts_with("hci"))
					part.resize(std::min(part.find(':'), part.size()));
				origin.place += "/" + part;
			}
			std::free(real);
		}
		if (!origin.place.empty() || !socket.empty())
			origin.place += " " + socket;
		return origin;
	}
}

void set_origin(SDL_JoystickID which, Origin origin)
{
	s_origins[which] = std::move(origin);
}

const std::string& Names::know(SDL_JoystickID which, const std::string& model, Origin origin)
{
	const auto count = std::count_if(m_known.begin(), m_known.end(), [&](const Known& k) { return k.model == model; });
	return m_known.emplace_back(which, model, count ? model + "#" + std::to_string(count + 1) : model, std::move(origin)).id;
}

std::vector<Names::Found> Names::start()
{
	struct Plugged
	{
		std::string model;
		Origin origin;
		SDL_JoystickID which;
	};
	std::vector<Plugged> plugged;
	int count = 0;
	SDL_JoystickID* ids = SDL_GetGamepads(&count);
	for (int i = 0; ids && i < count; i++)
		plugged.emplace_back(guid(ids[i]), origin_of(ids[i]), ids[i]);
	SDL_free(ids);
	// Only alike ones change places
	for (usz i = 0; i < plugged.size(); i++)
		for (usz k = i + 1; k < plugged.size(); k++)
			if (plugged[i].model == plugged[k].model && std::tie(plugged[k].origin, plugged[k].which) < std::tie(plugged[i].origin, plugged[i].which))
				std::swap(plugged[i], plugged[k]);
	std::vector<Found> found;
	for (const Plugged& p : plugged)
		found.emplace_back(p.which, know(p.which, p.model, p.origin));
	return found;
}

const std::string& Names::add(SDL_JoystickID which, bool keep)
{
	for (const Known& known : m_known)
		if (known.which == which)
			return known.id;
	const std::string model = guid(which);
	Origin origin = origin_of(which);

	// The likeliest of those that are gone. A serial number is sometimes known only a moment later
	Known* best = nullptr;
	int best_fit = 0;
	for (Known& known : m_known)
	{
		if (known.which || known.model != model)
			continue;
		const bool same_place = !origin.place.empty() && known.origin.place == origin.place;
		const bool same_serial = known.origin.serial == origin.serial, unsure = known.origin.serial.empty() || origin.serial.empty();
		const int fit = !keep ? 1 : same_serial ? (same_place ? 4 : 2) : unsure ? (same_place ? 3 : 1) : 0;
		if (fit > best_fit)
		{
			best = &known;
			best_fit = fit;
		}
	}
	if (!best)
		return know(which, model, std::move(origin));
	best->which = which;
	if (origin.serial.empty() && keep)
		origin.serial = best->origin.serial;
	best->origin = std::move(origin);
	return best->id;
}

void Names::remove(SDL_JoystickID which)
{
	for (Known& known : m_known)
		if (known.which == which)
			known.which = 0;
}

std::string Names::of(SDL_JoystickID which) const
{
	for (const Known& known : m_known)
		if (known.which == which)
			return known.id;
	return {};
}

namespace
{
	// Some take a moment to be found
	void wait_for_controllers()
	{
		for (int i = 0; i < 6; i++)
		{
			SDL_PumpEvents();
			SDL_Delay(50);
		}
	}
}

std::vector<std::pair<std::string, std::string>> list_controllers()
{
	std::vector<std::pair<std::string, std::string>> list;
	for (const auto& [which, id] : Names().start())
	{
		const char* name = SDL_GetGamepadNameForID(which);
		list.emplace_back(id, name ? name : "Controller");
	}
	return list;
}

int command_controllers()
{
	SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
	if (!SDL_Init(SDL_INIT_GAMEPAD))
		fail("controllers-failed", "the controllers can't be read: "s + SDL_GetError());
	wait_for_controllers();
	std::string json;
	for (const auto& [id, name] : list_controllers())
		json += (json.empty() ? "\n  {\"id\": " : ",\n  {\"id\": ") + in_quotes(id) + ", \"name\": " + in_quotes(name) + "}";
	say("[" + json + (json.empty() ? "]\n" : "\n]\n"));
	leave(0);
}

void Input::start(const std::vector<std::pair<std::string, int>>& chosen, bool rumble, bool motion, bool only, bool background)
{
	for (const auto& [id, player] : chosen)
		m_players[id] = player - 1;
	s_rumble = rumble;
	m_motion = motion;
	m_only = only;
	m_background = background;
	if (only)
		wait_for_controllers(); // as "controllers" does: other copies have to see the same ones
	for (const Names::Found& found : m_names.start())
		add(found.which);
	publish();
}

std::optional<u32> Input::player_of(const std::string& id) const
{
	if (const auto found = m_players.find(id); found != m_players.end())
		return found->second;
	return m_only ? std::nullopt : std::optional<u32>(0);
}

bool Input::takes(const SDL_Event& e)
{
	if (e.type >= SDL_EVENT_JOYSTICK_AXIS_MOTION && e.type < SDL_EVENT_FINGER_DOWN)
	{
		// All of these have it at the same place
		const SDL_JoystickID which = e.gdevice.which;
		if (e.type == SDL_EVENT_GAMEPAD_ADDED)
			m_names.add(which, m_only);
		// (a controller with motion sensors sends hundreds of these a second)
		bool ours = true;
		if (m_only)
		{
			const std::string id = m_names.of(which);
			ours = !id.empty() && player_of(id);
		}
		if (e.type == SDL_EVENT_GAMEPAD_REMOVED)
			m_names.remove(which);
		return ours;
	}
	const bool typed = (e.type >= SDL_EVENT_KEY_DOWN && e.type < SDL_EVENT_JOYSTICK_AXIS_MOTION) || (e.type >= SDL_EVENT_FINGER_DOWN && e.type < SDL_EVENT_CLIPBOARD_UPDATE) ||
		(e.type >= SDL_EVENT_PEN_PROXIMITY_IN && e.type <= SDL_EVENT_PEN_AXIS);
	return !typed || player_of("keyboard");
}

void Input::add(SDL_JoystickID which)
{
	if (m_pads.contains(which))
		return;
	Pad pad;
	pad.id = m_names.of(which);
	const std::optional<u32> player = player_of(pad.id);
	if (!player)
	{
		pogue_log.notice("Controller %s: not this copy's", pad.id);
		return;
	}
	if (!(pad.gamepad = SDL_OpenGamepad(which)))
		return;
	pad.player = *player;
	if (m_motion && SDL_GamepadHasSensor(pad.gamepad, SDL_SENSOR_ACCEL))
	{
		pad.has_motion = SDL_SetGamepadSensorEnabled(pad.gamepad, SDL_SENSOR_ACCEL, true);
		SDL_SetGamepadSensorEnabled(pad.gamepad, SDL_SENSOR_GYRO, true);
		pad.accel = {0.f, SDL_STANDARD_GRAVITY, 0.f};
	}
	SDL_SetGamepadPlayerIndex(pad.gamepad, static_cast<int>(pad.player));
	pogue_log.notice("Controller %s (%s): player %d", pad.id, SDL_GetGamepadName(pad.gamepad) ? SDL_GetGamepadName(pad.gamepad) : "", pad.player + 1);
	m_pads.emplace(which, std::move(pad));
}

void Input::event(const SDL_Event& e)
{
	const auto pad_of = [&](SDL_JoystickID which) -> Pad*
	{
		const auto found = m_pads.find(which);
		return found == m_pads.end() ? nullptr : &found->second;
	};
	switch (e.type)
	{
	case SDL_EVENT_GAMEPAD_ADDED:
		add(e.gdevice.which);
		break;
	case SDL_EVENT_GAMEPAD_REMOVED:
		if (Pad* pad = pad_of(e.gdevice.which))
		{
			SDL_Gamepad* gone = pad->gamepad;
			m_pads.erase(e.gdevice.which);
			publish(); // before it is closed: the game may be shaking it
			SDL_CloseGamepad(gone);
		}
		break;
	case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
	case SDL_EVENT_GAMEPAD_BUTTON_UP:
		if (Pad* pad = pad_of(e.gbutton.which); pad && e.gbutton.button < pad->buttons.size())
			pad->buttons[e.gbutton.button] = e.gbutton.down;
		break;
	case SDL_EVENT_GAMEPAD_AXIS_MOTION:
		if (Pad* pad = pad_of(e.gaxis.which); pad && e.gaxis.axis < pad->axes.size())
			pad->axes[e.gaxis.axis] = e.gaxis.value;
		break;
	case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
		if (Pad* pad = pad_of(e.gsensor.which))
		{
			auto& values = e.gsensor.sensor == SDL_SENSOR_GYRO ? pad->gyro : pad->accel;
			if (e.gsensor.sensor == SDL_SENSOR_GYRO || e.gsensor.sensor == SDL_SENSOR_ACCEL)
				std::copy_n(e.gsensor.data, 3, values.begin());
			// Hundreds a second: the game gets them together, with turned()
			m_changed = true;
		}
		return;
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
		m_keys[e.key.scancode] = e.key.down;
		break;
	default:
		return;
	}
	publish();
}

void Input::release()
{
	m_keys.clear();
	for (auto& [which, pad] : m_pads)
	{
		pad.buttons = {};
		pad.axes = {};
	}
	publish();
}

void Input::focus_lost()
{
	// Keys that are let go elsewhere aren't told. Nor are a controller's buttons, unless they are heard there too
	if (!m_background)
		return release();
	m_keys.clear();
	publish();
}

void Input::look_again()
{
	for (auto& [which, pad] : m_pads)
		for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++)
			pad.axes[i] = SDL_GetGamepadAxis(pad.gamepad, static_cast<SDL_GamepadAxis>(i));
	publish();
}

void Input::turned()
{
	if (m_changed)
		publish();
}

void Input::publish()
{
	m_changed = false;
	std::array<PlayerState, players> state;
	std::array<std::array<f32, 4>, players> sticks{};
	std::array<std::vector<SDL_Gamepad*>, players> gamepads;
	const auto press = [&](u32 player, Control button, u8 value) { state[player].buttons[button] = std::max(state[player].buttons[button], value); };
	const auto move = [&](u32 player, int which, f32 value)
	{
		if (std::abs(value) > std::abs(sticks[player][which]))
			sticks[player][which] = value;
	};

	// There is always somebody
	state[0].connected = true;
	if (const std::optional<u32> typist = player_of("keyboard"))
	{
		state[*typist].connected = true;
		const auto down = [&](SDL_Scancode code) { const auto found = m_keys.find(code); return found != m_keys.end() && found->second; };
		for (const Key& key : keys)
			if (down(key.code))
				press(*typist, key.button, 255);
		for (const StickKey& key : stick_keys)
			move(*typist, key.stick, f32(down(key.more)) - f32(down(key.less)));
	}

	for (const auto& [which, pad] : m_pads)
	{
		const u32 player = pad.player;
		PlayerState& to = state[player];
		to.connected = true;
		gamepads[player].push_back(pad.gamepad);
		for (const auto& [from, button] : pad_buttons)
			if (pad.buttons[from])
				press(player, button, 255);
		press(player, button_l2, static_cast<u8>(std::clamp<int>(pad.axes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER], 0, 32767) * 255 / 32767));
		press(player, button_r2, static_cast<u8>(std::clamp<int>(pad.axes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER], 0, 32767) * 255 / 32767));
		const auto [lx, ly] = stick(pad.axes[SDL_GAMEPAD_AXIS_LEFTX], pad.axes[SDL_GAMEPAD_AXIS_LEFTY]);
		const auto [rx, ry] = stick(pad.axes[SDL_GAMEPAD_AXIS_RIGHTX], pad.axes[SDL_GAMEPAD_AXIS_RIGHTY]);
		move(player, 0, lx);
		move(player, 1, ly);
		move(player, 2, rx);
		move(player, 3, ry);
		if (pad.has_motion)
		{
			// The console's sensors give 113 for the earth's pull, and 123 for a quarter turn a second
			for (int i = 0; i < 3; i++)
				to.sensors[i] = sensor(512.f - pad.accel[i] / SDL_STANDARD_GRAVITY * 113.f);
			to.sensors[3] = sensor(512.f + pad.gyro[1] * 57.29578f * 123.f / 90.f);
		}
	}
	for (usz i = 0; i < players; i++)
		for (int k = 0; k < 4; k++)
			state[i].sticks[k] = stick_byte(sticks[i][k]);

	std::lock_guard lock(s_mutex);
	s_state = state;
	s_gamepads = std::move(gamepads);
}

// ---- RPCS3's side: this class in place of its own, which needs Qt

pad_thread::pad_thread(void* curthread, void* curwindow, std::string_view title_id)
	: m_curthread(curthread), m_curwindow(curwindow)
{
	pad::g_title_id = title_id;
	pad::g_pad_thread = this;
	pad::g_started = false;
}

pad_thread::~pad_thread()
{
	pad::g_pad_thread = nullptr;
	std::lock_guard lock(s_mutex);
	for (const auto& list : s_gamepads)
		for (SDL_Gamepad* gamepad : list)
			SDL_RumbleGamepad(gamepad, 0, 0, 0);
}

void pad_thread::Init()
{
	const input::product_info product = input::get_product_info(input::product_type::playstation_3_controller);
	std::lock_guard lock(pad::g_pad_mutex);
	num_ldd_pad = 0;
	m_info.now_connect = 0;
	for (u32 i = 0; i < players; i++)
	{
		const bool was_ldd = m_pads[i] && m_pads[i]->ldd;
		auto pad = std::make_shared<Pad>(pad_handler::ds3, i, CELL_PAD_STATUS_DISCONNECTED, 0, CELL_PAD_DEV_TYPE_STANDARD);
		pad->Init(CELL_PAD_STATUS_DISCONNECTED,
			CELL_PAD_CAPABILITY_PS3_CONFORMITY | CELL_PAD_CAPABILITY_PRESS_MODE | CELL_PAD_CAPABILITY_HP_ANALOG_STICK | CELL_PAD_CAPABILITY_ACTUATOR | CELL_PAD_CAPABILITY_SENSOR_MODE,
			CELL_PAD_DEV_TYPE_STANDARD, CELL_PAD_PCLASS_TYPE_STANDARD, product.pclass_profile, product.vendor_id, product.product_id, 50);

		constexpr std::pair<u32, u32> codes[button_count] = {
			{CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_UP}, {CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_DOWN},
			{CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_LEFT}, {CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_RIGHT},
			{CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_L3}, {CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_R3},
			{CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_START}, {CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_SELECT},
			{CELL_PAD_BTN_OFFSET_DIGITAL1, CELL_PAD_CTRL_PS},
			{CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_CROSS}, {CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_SQUARE},
			{CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_CIRCLE}, {CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_TRIANGLE},
			{CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_L1}, {CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_L2},
			{CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_R1}, {CELL_PAD_BTN_OFFSET_DIGITAL2, CELL_PAD_CTRL_R2},
		};
		for (const auto& [offset, code] : codes)
			pad->m_buttons.emplace_back(offset, std::vector<std::set<u32>>{}, code);
		pad->m_sticks[0] = AnalogStick(CELL_PAD_BTN_OFFSET_ANALOG_LEFT_X, {}, {});
		pad->m_sticks[1] = AnalogStick(CELL_PAD_BTN_OFFSET_ANALOG_LEFT_Y, {}, {});
		pad->m_sticks[2] = AnalogStick(CELL_PAD_BTN_OFFSET_ANALOG_RIGHT_X, {}, {});
		pad->m_sticks[3] = AnalogStick(CELL_PAD_BTN_OFFSET_ANALOG_RIGHT_Y, {}, {});
		pad->m_sensors[0] = AnalogSensor(CELL_PAD_BTN_OFFSET_SENSOR_X, 0, 0, 0, DEFAULT_MOTION_X);
		pad->m_sensors[1] = AnalogSensor(CELL_PAD_BTN_OFFSET_SENSOR_Y, 0, 0, 0, DEFAULT_MOTION_Y);
		pad->m_sensors[2] = AnalogSensor(CELL_PAD_BTN_OFFSET_SENSOR_Z, 0, 0, 0, DEFAULT_MOTION_Z);
		pad->m_sensors[3] = AnalogSensor(CELL_PAD_BTN_OFFSET_SENSOR_G, 0, 0, 0, DEFAULT_MOTION_G);
		pad->m_vibrate_motors[0] = VibrateMotor(true);
		pad->m_vibrate_motors[1] = VibrateMotor(false);
		m_pads[i] = pad;
		if (was_ldd)
			InitLddPad(i, nullptr);
	}
}

void pad_thread::apply_copilots()
{
	std::array<PlayerState, players> state;
	{
		std::lock_guard lock(s_mutex);
		state = s_state;
	}

	u32 connected = 0;
	{
		std::lock_guard lock(pad::g_pad_mutex);
		for (usz i = 0; i < players; i++)
		{
			Pad& pad = *m_pads[i];
			if (pad.ldd)
				continue;
			const PlayerState& from = state[i];
			if (from.connected != pad.is_connected())
			{
				if (from.connected)
					pad.m_port_status |= CELL_PAD_STATUS_CONNECTED;
				else
					pad.m_port_status &= ~CELL_PAD_STATUS_CONNECTED;
				pad.m_port_status |= CELL_PAD_STATUS_ASSIGN_CHANGES;
			}
			connected += from.connected;
			pad.m_buttons_external.resize(pad.m_buttons.size());
			for (usz k = 0; k < pad.m_buttons.size(); k++)
			{
				Button& to = pad.m_buttons[k];
				to.m_value = from.buttons[k];
				to.m_pressed = from.buttons[k] > 0;
				pad.m_buttons_external[k] = {to.m_offset, to.m_outKeyCode, to.m_value, to.m_pressed};
			}
			for (usz k = 0; k < 4; k++)
			{
				pad.m_sticks[k].m_value = from.sticks[k];
				pad.m_sticks_external[k] = {pad.m_sticks[k].m_offset, from.sticks[k]};
				pad.m_sensors[k].m_value = from.sensors[k];
			}
			pad.m_cable_state = 1;
			pad.m_battery_level = 100;
		}
	}
	m_info.now_connect = connected + num_ldd_pad;
}

void pad_thread::update_pad_states()
{
	for (usz i = 0; i < players; i++)
	{
		const bool connected = m_pads[i]->is_connected();
		if (m_pads_connected[i] == connected)
			continue;
		m_pads_connected[i] = connected;
		pad_state_notify_state_change(i, connected ? CELL_PAD_STATUS_CONNECTED : CELL_PAD_STATUS_DISCONNECTED);
	}
}

void pad_thread::operator()()
{
	Init();
	pad::g_reset = false;
	pad::g_started = true;

	std::array<std::pair<u8, u8>, players> shaking{};
	std::array<u64, players> shaken{};
	while (thread_ctrl::state() != thread_state::aborting)
	{
		if (pad::g_reset.exchange(false))
			Init();
		apply_copilots();
		if (Emu.IsRunning())
			update_pad_states();

		// SDL stops a controller by itself after the time it is given, so a game that hangs doesn't shake for ever
		const u64 now = get_system_time();
		for (usz i = 0; i < players; i++)
		{
			const bool still = Emu.IsPaused() || !s_rumble;
			const std::pair<u8, u8> wanted = still ? std::pair<u8, u8>{} : std::pair{m_pads[i]->m_vibrate_motors[0].value, m_pads[i]->m_vibrate_motors[1].value};
			const bool any = wanted.first || wanted.second;
			if (wanted == shaking[i] && !(any && now - shaken[i] > 500'000))
				continue;
			shaking[i] = wanted;
			shaken[i] = now;
			std::lock_guard lock(s_mutex);
			for (SDL_Gamepad* gamepad : s_gamepads[i])
				if (window::hears(SDL_GetGamepadID(gamepad)))
					SDL_RumbleGamepad(gamepad, static_cast<u16>(wanted.first * 257), wanted.second ? 65535 : 0, any ? 1000 : 0);
		}

		// After a dialog of the console closed, the game sees nothing until its buttons are let go
		if (m_info.ignore_input && !(m_info.system_info & CELL_PAD_INFO_INTERCEPTED))
		{
			bool pressed = false;
			for (const auto& pad : m_pads)
				for (const usz k : {button_start, button_select, button_cross, button_circle, button_square, button_triangle})
					pressed |= pad->is_connected() && !pad->ldd && pad->m_buttons[k].m_pressed;
			if (!pressed)
				m_info.ignore_input = false;
		}

		thread_ctrl::wait_for(Emu.IsPaused() ? 10'000 : 1'000);
	}
	pad::g_started = false;
}

void pad_thread::SetRumble(u32 pad, u8 large_motor, u8 small_motor)
{
	if (pad >= m_pads.size() || !m_pads[pad])
		return;
	m_pads[pad]->m_last_rumble_time_us = get_system_time();
	m_pads[pad]->m_vibrate_motors[0].value = large_motor;
	m_pads[pad]->m_vibrate_motors[1].value = small_motor;
}

void pad_thread::SetIntercepted(bool intercepted)
{
	if (intercepted)
	{
		m_info.system_info |= CELL_PAD_INFO_INTERCEPTED;
		m_info.ignore_input = true;
	}
	else
	{
		m_info.system_info &= ~CELL_PAD_INFO_INTERCEPTED;
	}
}

void pad_thread::InitLddPad(u32 handle, const u32* port_status)
{
	if (handle >= m_pads.size())
		return;
	const input::product_info product = input::get_product_info(input::product_type::playstation_3_controller);
	m_pads[handle]->ldd = true;
	m_pads[handle]->Init(port_status ? *port_status : CELL_PAD_STATUS_CONNECTED | CELL_PAD_STATUS_ASSIGN_CHANGES | CELL_PAD_STATUS_CUSTOM_CONTROLLER,
		CELL_PAD_CAPABILITY_PS3_CONFORMITY, CELL_PAD_DEV_TYPE_LDD, CELL_PAD_PCLASS_TYPE_STANDARD, product.pclass_profile, product.vendor_id, product.product_id, 50);
	num_ldd_pad++;
}

// A controller the game makes itself, on a port nobody plays at
s32 pad_thread::AddLddPad()
{
	std::lock_guard lock(s_mutex);
	for (u32 i = 0; i < players; i++)
	{
		if (!s_state[i].connected && !m_pads[i]->ldd)
		{
			InitLddPad(i, nullptr);
			return i;
		}
	}
	return -1;
}

void pad_thread::UnregisterLddPad(u32 handle)
{
	auto& pad = ::at32(m_pads, handle);
	pad->ldd = false;
	pad->m_port_status &= ~CELL_PAD_STATUS_CONNECTED;
	pad->m_port_status |= CELL_PAD_STATUS_ASSIGN_CHANGES;
	num_ldd_pad--;
}

void pad_thread::open_home_menu()
{
}

void pad_thread::set_target_window(void*)
{
}

std::shared_ptr<PadHandlerBase> pad_thread::GetHandler(pad_handler)
{
	return nullptr;
}

void pad_thread::InitPadConfig(cfg_pad&, pad_handler, std::shared_ptr<PadHandlerBase>&)
{
}
