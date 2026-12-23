// What we draw over RPCS3's picture, with its own overlay renderer
#pragma once

#include "util/types.hpp"

#include <string>

extern "C" {
#include "pogue_overlay.h"
}

// ---- the menu and the title bar

// Takes over what pogue-overlay wants drawn. The main thread
void show_layers(const PogueOverlayLayer* layers, int count);
// Puts them above everything else RPCS3 shows, and asks for a new picture if they changed. The main thread, often
void refresh_layers();

// ---- while the game is made ready

struct LoadingText
{
	std::string title, wait;
	bool lines = false; // also as JSON on stdout
};
void set_loading_text(LoadingText text);
// step: "shaders" or "programs". small: a line at the bottom, over the game
void show_loading(const char* step, u64 done, u64 total, bool small);
void hide_loading();
// Whether the loading screen is there in place of a game
bool is_loading();
