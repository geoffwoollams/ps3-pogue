// Sees to it that the program is gone soon after the player wants it to end, whatever part of it is stuck
#pragma once

#include <string_view>

namespace watch
{
	// Once, on the main thread, before end() may be called
	void start();
	// The game is to end. From any thread, and from a signal handler
	void end();
	// A file is about to change. From any thread
	void changes(std::string_view path);
}
