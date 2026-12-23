// Controllers and the keyboard: SDL's events in, a PlayStation 3's controllers out
#pragma once

#include "common.h"

#include <SDL3/SDL.h>
#include <array>
#include <map>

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

class Input
{
public:
	// The main thread's. players: ids and their player, from 1
	void start(const std::vector<std::pair<std::string, int>>& players, bool rumble, bool motion);
	// An event that is for the game
	void event(const SDL_Event& event);
	// The menu has the input now: everything is let go of
	void release();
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
	u32 player_of(const std::string& id) const;

	std::map<SDL_JoystickID, Pad> m_pads;
	std::map<std::string, u32> m_players;
	std::map<SDL_Scancode, bool> m_keys;
	bool m_motion = true;
};

// The controllers' ids, as every runner of Pogue has them: alike ones have #2, #3... from the second
std::vector<std::pair<std::string, std::string>> list_controllers();
