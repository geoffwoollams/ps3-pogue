#include "stdafx.h"
#include "watch.h"
#include "crash.h"
#include "host.h"
#include "window.h"

#include "Emu/System.h"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <semaphore.h>
#include <string_view>
#include <thread>
#include <unistd.h>

LOG_CHANNEL(pogue_log, "POGUE");

namespace
{
	// In milliseconds
	constexpr u64 for_game = 6500;     // a game gets this long to save and end by itself: RPCS3 ends it before that
	constexpr u64 for_main = 1500;     // and this long if the main thread, which would end it, has been stuck
	constexpr u64 main_stuck = 1000;   // for as long as this
	constexpr u64 for_core = 1500;     // once RPCS3 stops all it runs, this long may pass with no sign of it
	constexpr u64 for_files = 500;     // the game's files count as being written this long after the last of it
	constexpr u64 for_file = 10'000;   // and one that was opened to write to can be written this long
	constexpr u64 at_most = 20'000;    // drivers take several seconds to let go of everything when other programs do the same
	constexpr u64 between_looks = 250; // at the threads
	constexpr u64 written = 65536;     // bytes in one look at the disk; the log has less

	sem_t s_wanted;
	std::atomic<u64> s_changed_at = 0;

	u64 now()
	{
		timespec t{};
		::clock_gettime(CLOCK_MONOTONIC, &t);
		return t.tv_sec * 1000ull + t.tv_nsec / 1'000'000;
	}

	// What the program has written to disks until now, in bytes
	u64 all_written()
	{
		char text[256]{};
		const int file = ::open("/proc/self/io", O_RDONLY | O_CLOEXEC);
		if (file < 0)
			return 0;
		const ssize_t size = ::read(file, text, sizeof(text) - 1);
		::close(file);
		const char* const at = size > 0 ? std::strstr(text, "\nwrite_bytes: ") : nullptr;
		return at ? std::strtoull(at + 14, nullptr, 10) : 0;
	}

	// What the threads are doing. Stopping takes long when a driver or a disk is slow, or something is still being compiled
	class Threads
	{
	public:
		// Something works on since the last look. A part of the game that computes without an end doesn't
		bool work = false;
		// The main thread waits for a driver or a disk, or they work for it
		bool main_works = false;

		void look()
		{
			std::map<int, Times> found;
			work = main_works = false;
			const int self = ::gettid(), main = ::getpid();
			DIR* const folder = ::opendir("/proc/self/task");
			while (const dirent* const entry = folder ? ::readdir(folder) : nullptr)
			{
				const int id = std::atoi(entry->d_name);
				if (id <= 0 || id == self)
					continue;
				char text[512]{};
				const int file = ::open(("/proc/self/task/"s + entry->d_name + "/stat").c_str(), O_RDONLY | O_CLOEXEC);
				if (file < 0)
					continue;
				const ssize_t size = ::read(file, text, sizeof(text) - 1);
				::close(file);
				const char* const name = size > 0 ? std::strchr(text, '(') : nullptr;
				const char* const rest = name ? std::strrchr(text, ')') : nullptr;
				char state = 0;
				Times now;
				if (!rest || std::sscanf(rest + 1, " %c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &state, &now.own, &now.system) != 3)
					continue;
				found[id] = now;
				const auto before = m_times.find(id);
				if (before == m_times.end())
					continue;
				// In hundredths of a second: an eighth of the time, as others may need the processor too
				constexpr unsigned long long enough = between_looks / 80;
				const bool in_system = state == 'D' || now.system - before->second.system >= enough;
				const std::string_view called(name + 1, rest - name - 1);
				const bool game = id == main || called.starts_with("PPU[") || called.starts_with("SPU[") || called.starts_with("rsx::thread");
				if (in_system || (!game && now.own - before->second.own >= enough))
					work = true;
				if (id == main)
					main_works = in_system;
			}
			if (folder)
				::closedir(folder);
			work |= found.size() < m_times.size();
			m_times = std::move(found);
		}

	private:
		struct Times
		{
			unsigned long long own = 0, system = 0;
		};
		std::map<int, Times> m_times;
	};

	[[noreturn]] void wait_for_end()
	{
		while (::sem_wait(&s_wanted) != 0) {}
		const u64 start = now();
		u64 bytes = all_written(), written_at = 0, looked_at = start, worked_at = start, main_worked_at = start, stopping_at = 0;
		Threads threads;
		threads.look();
		while (true)
		{
			::usleep(50'000);
			const u64 time = now();
			if (const u64 count = all_written(); count - std::exchange(bytes, count) > written)
				written_at = time;
			if (time - looked_at >= between_looks)
			{
				looked_at = time;
				threads.look();
				if (threads.work)
					worked_at = time;
				if (threads.main_works || window::since_turn() < main_stuck)
					main_worked_at = time;
			}
			const u64 changed_at = s_changed_at;
			const bool writes = changed_at && (time < changed_at + for_files || (time < changed_at + for_file && time < written_at + for_files));
			if (time - start >= at_most || (stopping_at && time - std::max(stopping_at, worked_at) >= for_core && !writes))
			{
				// With what the log still has to say, if that doesn't hang too
				::alarm(2);
				logs::listener::sync_all();
				::_exit(0);
			}
			if (stopping_at)
				continue;
			if (const system_state state = Emu.GetStatus(false); state == system_state::stopping || state == system_state::stopped)
				stopping_at = time;
			else if (time - start >= for_game)
			{
				pogue_log.error("The game doesn't end by itself");
				on_main([] { Emu.Kill(true); });
				stopping_at = time;
			}
			else if (time - main_worked_at >= for_main && !writes)
			{
				// Only that thread could end the game
				pogue_log.error("The game doesn't end by itself: the main thread is stuck");
				crash::tell_game_output();
				::alarm(2);
				logs::listener::sync_all();
				::_exit(0);
			}
		}
	}

	// The main thread sees that the player closes the window, but not while it is stuck
	[[noreturn]] void look_at_window()
	{
		while (true)
		{
			::usleep(100'000);
			// Starting a game keeps the main thread busy for as long as the disk takes
			const system_state state = Emu.GetStatus(false);
			if (window::closed_while_stuck(state == system_state::running || state == system_state::paused || state == system_state::frozen))
				watch::end();
		}
	}
}

void watch::start()
{
	::sem_init(&s_wanted, 0, 0);
	// Signals are for the other threads
	sigset_t ours, before;
	::sigemptyset(&ours);
	for (const int signal : {SIGTERM, SIGINT, SIGHUP, SIGALRM})
		::sigaddset(&ours, signal);
	::pthread_sigmask(SIG_BLOCK, &ours, &before);
	std::thread(wait_for_end).detach();
	std::thread(look_at_window).detach();
	::pthread_sigmask(SIG_SETMASK, &before, nullptr);
}

void watch::changes(std::string_view path)
{
	// What the console keeps, saves too. The translated code may be cut short
	if (path.find("/dev_hdd0/") != umax)
		s_changed_at = now();
}

void watch::end()
{
	const int error = errno;
	::sem_post(&s_wanted);
	errno = error;
}
