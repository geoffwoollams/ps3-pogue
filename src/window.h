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
	virtual void focus_lost() = 0;
	virtual void menu(bool open) = 0;
	virtual void screenshot() = 0;
};

namespace window
{
	// Ends the program with "no-window" if there is no display. opengl: for that renderer in place of Vulkan.
	// background: controllers are heard while another window is in front
	void open(const std::string& title, bool windowed, bool opengl, bool background, WindowHandler& handler);
	void set_title(const std::string& title);
	// Handles what happened, at most `wait` ms after now, and updates what is drawn over the game
	void turn(int wait);
	// From any thread: turn() returns at once
	void wake();
	bool menu_open();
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
