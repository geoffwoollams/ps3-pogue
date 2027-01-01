// Controllers and the keyboard: SDL's events in, a PlayStation 3's controllers out
#pragma once

#include "common.h"

#include <SDL3/SDL.h>
#include <array>
#include <map>
#include <optional>

enum Control : u32
{
	button_up, button_down, button_left, button_right, button_l3, button_r3, button_start, button_select, button_ps,
	button_cross, button_square, button_circle, button_triangle, button_l1, button_l2, button_r1, button_r2,
	button_count
};

// One of the console's controllers, as the game sees it
struct PlayerState
{
	bool connected = false;
	std::array<u8, button_count> buttons{};              // how far each is pressed, 0 to 255
	std::array<u8, 4> sticks{128, 128, 128, 128};        // left x, left y, right x, right y; 0 is left and up
	std::array<u16, 4> sensors{512, 399, 512, 512};
	s32 battery = -1;                                    // percent; -1: on a cable
};

// Which of several controllers of one model it is, as far as that can be told without opening it
struct Origin
{
	std::string serial; // its number or Bluetooth address; many have none, or all the same
	std::string place;  // the socket it is plugged into
	bool operator==(const Origin&) const = default;
	auto operator<=>(const Origin&) const = default;
};
// For made-up controllers, which have none
void set_origin(SDL_JoystickID which, Origin origin);

// The controllers' ids: SDL's for the model, and #2, #3... from the second alike one. Which is the second doesn't depend on
// the order they were found in, so that several copies of the program mean the same one.
class Names
{
public:
	struct Found
	{
		SDL_JoystickID which;
		std::string id;
	};
	// Those plugged in now
	std::vector<Found> start();
	// One that was plugged in later. keep: one that was here before gets its id again, and no other gets it
	const std::string& add(SDL_JoystickID which, bool keep);
	void remove(SDL_JoystickID which);
	// Empty: not known
	std::string of(SDL_JoystickID which) const;

private:
	struct Known
	{
		SDL_JoystickID which; // 0: unplugged
		std::string model, id;
		Origin origin;
	};
	const std::string& know(SDL_JoystickID which, const std::string& model, Origin origin);
	std::vector<Known> m_known;
};

class Input
{
public:
	// The main thread's. players: ids and their player, from 1. only: other devices are ignored, not player 1's.
	// background: controllers are heard while another window is in front
	void start(const std::vector<std::pair<std::string, int>>& players, bool rumble, bool motion, bool only, bool background);
	// Whether an event is from a device that is used, or from none. For every event, before event()
	bool takes(const SDL_Event& event);
	// An event that is for the game
	void event(const SDL_Event& event);
	// The menu has the input now: everything is let go of
	void release();
	void focus_lost();
	// After the events of one turn: the game gets what wasn't given on at once
	void turned();
	// Reads the sticks again, which may have been moved meanwhile
	void look_again();
	bool any_controller() const { return !m_pads.empty(); }

private:
	struct Pad
	{
		SDL_Gamepad* gamepad = nullptr;
		std::string id;
		u32 player = 0;
		std::array<bool, SDL_GAMEPAD_BUTTON_COUNT> buttons{};
		std::array<s16, SDL_GAMEPAD_AXIS_COUNT> axes{};
		std::array<f32, 3> accel{}, gyro{};
		bool has_motion = false;
	};
	void add(SDL_JoystickID which);
	void publish();
	// Nothing: it is ignored
	std::optional<u32> player_of(const std::string& id) const;

	std::map<SDL_JoystickID, Pad> m_pads;
	std::map<std::string, u32> m_players;
	std::map<SDL_Scancode, bool> m_keys;
	Names m_names;
	bool m_motion = true, m_only = false, m_background = false, m_changed = false;
};

// Ids and names of the controllers plugged in
std::vector<std::pair<std::string, std::string>> list_controllers();
