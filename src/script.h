// Plays by itself, for tests: PS3_POGUE_SCRIPT names a file
#pragma once

#include <SDL3/SDL.h>
#include <functional>
#include <string>

struct ScriptHost
{
	std::function<void(const std::string& file, int width)> shot;
	std::function<void()> quit, report;
};

namespace script
{
	// Reads the script. Ends the program with "bad-script" if something is wrong with it. Before the controllers are started
	void open(ScriptHost host);
	// Before the window's events, often. ready: the game is being played, so the time counts
	void turn(bool ready);
	bool active();
}
