// ps3-pogue: what log.txt says when a run ends badly. GPL-2.0-only, as RPCS3 is.
#pragma once

#include <cstddef>
#include <string>

namespace crash
{
	// Where the end of some text begins, cut at a line start. `data` is the last `size` bytes of it, with the one byte before
	// what is wanted in front when `more_before`
	inline std::size_t tail_start(const char* data, std::size_t size, bool more_before)
	{
		if (!more_before)
			return 0;
		for (std::size_t i = 0; i < size; i++)
			if (data[i] == '\n')
				return i + 1;
		return size ? 1 : 0; // one long line: its end
	}

	// After the log is open in this folder: the one before it is gone from it already, and the game has printed nothing yet
	void prepare(const std::string& folder);
	// The end of what the game printed, into the log, once. RPCS3 puts all of it there only when it stops in order
	void tell_game_output();
	// SIGABRT, SIGBUS and SIGFPE are told in the log. SIGSEGV and SIGILL stay RPCS3's
	void handle_signals();
	// The program ends badly, and in this many seconds at the latest, whatever it still waits for. Safe in a signal handler
	void deadline(unsigned seconds);
	bool is_failing();
}
