// The one window, with the menu and the title bar
#pragma once

#include "common.h"
#include "input.h"

#include <SDL3/SDL.h>
#include <memory>

extern "C" {
#include "pogue_overlay.h"
#include "pogue_overlay_sdl3.h"
}

class GSFrameBase;

struct WindowHandler
{
	virtual ~WindowHandler() = default;
	virtual void quit() = 0;
	virtual void pause(bool paused) = 0;
	virtual void volume(int percent) = 0;
	// Whether it is from a device this copy listens to. Nobody sees the others, the menu neither
	virtual bool takes(const SDL_Event& event) = 0;
	virtual void game_event(const SDL_Event& event) = 0;
	// After the events that came together
	virtual void events_done() = 0;
	virtual void focus_lost() = 0;
	virtual void menu(bool open) = 0;
	virtual void screenshot() = 0;
};

namespace window
{
	// Ends the program with "no-window" if there is no display. opengl: for that renderer in place of Vulkan.
	// given: the ids of the controllers that are this copy's and no other's. Null: it has those that are nobody's while its window is
	// the one used last
	void open(const std::string& title, bool windowed, bool opengl, const std::vector<std::string>* given, WindowHandler& handler);
	void set_title(const std::string& title);
	void set_icon(const std::string& png); // the game's own, for where the launcher gave none
	// Handles what happened, at most `wait` ms after now, and updates what is drawn over the game
	void turn(int wait);
	// From another thread: whether the last turn() is over a second ago and the player has asked to close the window since. With
	// `menu`, also whether it is over ten and they have pressed what opens the menu, which can't open: quitting is in there.
	// What happened is still there for the next turn
	bool closed_while_stuck(bool menu);
	// From any thread: how long ago the last turn() was, in milliseconds
	u64 since_turn();
	// From any thread: turn() returns at once
	void wake();
	bool menu_open();
	// From any thread: whether a controller is this copy's now, and not another program's
	bool hears(SDL_JoystickID which);
	void hide();
	PogueOverlay* overlay();
	SDL_Window* sdl();
	// Whether ours is a part of another program's window (POGUE_WINDOW_PARENT): that one gives it its place and size
	bool in_parent();
	// For tests: asks X11 about a window that doesn't exist
	void x_error();
	// The display's, or that of our part
	int display_height();

	std::unique_ptr<GSFrameBase> make_frame();
	// Takes the next picture; wants to know where to
	void take_picture(std::function<void(std::vector<u8>&& rgba, u32 width, u32 height)> done);
	// Pictures shown until now
	u64 pictures();
}
