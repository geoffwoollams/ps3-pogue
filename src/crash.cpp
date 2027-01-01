#include "stdafx.h"
#include "common.h"
#include "crash.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

LOG_CHANNEL(pogue_log, "POGUE");

namespace
{
	constexpr usz s_most = 64 * 1024; // of the game's output
	constexpr char s_heading[] = "--- the game's own output (end of TTY.log) ---";

	// Set before any signal is handled, as a handler can't make them
	char s_tty[4096];
	int s_log_file = -1; // RPCS3's own, for appending
	std::atomic<bool> s_told, s_failing;
	char s_buffer[s_most + 1];

	// Reads the end of TTY.log into s_buffer: safe in a signal handler
	std::string_view game_output()
	{
		const int file = s_tty[0] ? ::open(s_tty, O_RDONLY | O_CLOEXEC) : -1;
		if (file < 0)
			return {};
		const off_t end = ::lseek(file, 0, SEEK_END);
		const off_t from = end > static_cast<off_t>(s_most) ? end - static_cast<off_t>(s_most) - 1 : 0;
		usz size = 0;
		while (end > 0 && size < sizeof(s_buffer))
		{
			const ssize_t got = ::pread(file, s_buffer + size, sizeof(s_buffer) - size, from + static_cast<off_t>(size));
			if (got <= 0)
				break;
			size += got;
		}
		::close(file);
		const usz start = crash::tail_start(s_buffer, size, from > 0);
		return {s_buffer + start, size - start};
	}

	void put(std::string_view text)
	{
		while (s_log_file >= 0 && !text.empty())
		{
			const ssize_t written = ::write(s_log_file, text.data(), text.size());
			if (written <= 0)
				return;
			text.remove_prefix(written);
		}
	}

	// Where the program was: each caller's file and place in it
	void put_callers()
	{
		void* callers[40];
		const int count = ::backtrace(callers, 40);
		for (int i = 0; i < count; i++)
		{
			Dl_info where{};
			char line[200];
			const bool known = ::dladdr(callers[i], &where) && where.dli_fname;
			const char* const name = known ? std::strrchr(where.dli_fname, '/') : nullptr;
			const int length = std::snprintf(line, sizeof(line), "  %.60s+%#zx %.90s\n", name ? name + 1 : known ? where.dli_fname : "?",
				reinterpret_cast<usz>(callers[i]) - (known ? reinterpret_cast<usz>(where.dli_fbase) : 0), where.dli_sname ? where.dli_sname : "");
			put({line, std::min<usz>(std::max(length, 0), sizeof(line) - 1)});
		}
	}

	[[noreturn]] void crashed(int number, siginfo_t* info, void* context)
	{
		// One tells. Another thread that crashes meanwhile waits for it, and so loses nothing of what the first has to say
		static std::atomic<int> first;
		int nobody = 0;
		if (const int self = static_cast<int>(::syscall(SYS_gettid)); !first.compare_exchange_strong(nobody, self))
		{
			if (nobody == self)
				::_exit(1);
			while (true)
				::pause();
		}
		// Whatever this waits for, such as a lock that the crash left held
		crash::deadline(5);

		// What other threads logged just before gets written first
		const timespec moment{0, 200'000'000};
		::nanosleep(&moment, nullptr);

		const mcontext_t& at = static_cast<ucontext_t*>(context)->uc_mcontext;
#ifdef ARCH_ARM64
		const auto address = static_cast<unsigned long long>(at.pc);
#else
		const auto address = static_cast<unsigned long long>(at.gregs[REG_RIP]);
#endif
		char line[160];
		const int length = std::snprintf(line, sizeof(line), "\nthe emulator crashed: signal %d (%s) at %#llx, for the address %p\n", number,
			number == SIGABRT ? "SIGABRT" : number == SIGBUS ? "SIGBUS" : number == SIGFPE ? "SIGFPE" : "?", address, info->si_addr);
		put({line, std::min<usz>(std::max(length, 0), sizeof(line) - 1)});
		put_callers();

		if (!s_told.exchange(true))
			if (const std::string_view output = game_output(); !output.empty())
			{
				put(s_heading);
				put("\n");
				put(output);
				put("\n");
			}

		constexpr std::string_view text = "{\"error\": {\"code\": \"crashed\", \"message\": \"the emulator crashed\"}}\n";
		if (::write(out_file(), text.data(), text.size())) {}
		::_exit(1);
	}
}

void crash::prepare(const std::string& folder)
{
	std::snprintf(s_tty, sizeof(s_tty), "%s/cache/rpcs3/TTY.log", folder.c_str());
	// A run that ends before the emulator opens it would tell the last game's
	::unlink(s_tty);

	// RPCS3 writes the log where it last was, over anything added to its end: appending, neither does
	struct stat log{};
	if (::stat((folder + "/log.txt").c_str(), &log) != 0)
		return;
	for (int file = 3; file < 1024; file++)
		if (struct stat open{}; ::fstat(file, &open) == 0 && open.st_dev == log.st_dev && open.st_ino == log.st_ino && ::fcntl(file, F_SETFL, O_APPEND) == 0)
		{
			s_log_file = file;
			return;
		}
}

void crash::deadline(unsigned seconds)
{
	s_failing = true;
	::alarm(seconds);
}

bool crash::is_failing()
{
	return s_failing;
}

void crash::tell_game_output()
{
	if (s_told.exchange(true))
		return;
	if (const std::string_view output = game_output(); !output.empty())
		pogue_log.notice("\n%s\n%s", s_heading, std::string(output));
}

void crash::handle_signals()
{
	// The first call loads a library, which a handler mustn't
	void* one[1];
	::backtrace(one, 1);
	struct sigaction action{};
	action.sa_sigaction = crashed;
	action.sa_flags = SA_SIGINFO;
	sigemptyset(&action.sa_mask);
	for (const int number : {SIGABRT, SIGBUS, SIGFPE})
		::sigaction(number, &action, nullptr);
}
