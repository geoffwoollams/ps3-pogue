#include "stdafx.h"
#include "common.h"
#include "crash.h"
#include "core/lan.h"

#include "Emu/Cell/timers.hpp"
#include "Emu/System.h"
#include "Emu/system_config.h"
#include "Emu/system_utils.hpp"
#include "Utilities/Thread.h"
#include "rpcs3_version.h"
#include "util/sysinfo.hpp"

#include <csignal>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

LOG_CHANNEL(pogue_log, "POGUE");

extern std::string g_input_config_override;
std::string g_input_config_override;

namespace
{
	std::unique_ptr<logs::listener> s_log;
}

std::string in_quotes(std::string_view text)
{
	std::string out = "\"";
	for (usz i = 0; i < text.size();)
	{
		const u8 c = text[i];
		if (c < 0x80)
		{
			if (c == '"' || c == '\\')
				(out += '\\') += c;
			else if (c == '\n')
				out += "\\n";
			else if (c < 0x20 || c == 0x7f)
				fmt::append(out, "\\u%04x", c);
			else
				out += c;
			i++;
			continue;
		}
		// Only whole and shortest characters are UTF-8
		const usz length = c >= 0xf0 && c < 0xf5 ? 4 : c >= 0xe0 ? 3 : c >= 0xc2 ? 2 : 0;
		u32 code = length ? c & (0x7f >> length) : 0;
		bool good = length && c < 0xf5 && i + length <= text.size();
		for (usz k = 1; good && k < length; k++)
		{
			const u8 next = text[i + k];
			good = (next & 0xc0) == 0x80;
			code = code << 6 | (next & 0x3f);
		}
		good = good && !(length == 3 && (code < 0x800 || (code >= 0xd800 && code < 0xe000))) && !(length == 4 && (code < 0x10000 || code > 0x10ffff));
		if (good)
			out += text.substr(i, length);
		else
			out += "\xef\xbf\xbd";
		i += good ? length : 1;
	}
	return out += '"';
}

void say(std::string_view text)
{
	static std::mutex mutex;
	std::lock_guard lock(mutex);
	while (!text.empty())
	{
		const ssize_t written = ::write(out_file(), text.data(), text.size());
		if (written <= 0)
			return;
		text.remove_prefix(written);
	}
}

void leave(int status)
{
	lan::stop();
	if (s_log)
	{
		logs::listener::sync_all();
	}
	std::fflush(nullptr);
	::_exit(status);
}

void fail(std::string_view code, std::string_view message)
{
	static std::atomic_flag once;
	if (once.test_and_set())
	{
		// Another thread is telling already
		::sleep(5);
		::_exit(1);
	}
	// RPCS3 calls this where it crashed, too: a lock that was held there would be waited for without an end
	crash::deadline(10);
	say("{\"error\": {\"code\": " + in_quotes(code) + ", \"message\": " + in_quotes(message) + "}}\n");
	if (s_log)
	{
		pogue_log.error("%s: %s", code, message);
		crash::tell_game_output();
	}
	leave(1);
}

bool in_child(const std::function<std::string()>& work, std::string& answer, bool writes)
{
	int ends[2];
	if (::pipe2(ends, O_CLOEXEC) != 0)
		return false;
	const pid_t child = ::fork();
	if (child == 0)
	{
		::close(ends[0]);
		const rlimit memory{4ull << 30, 4ull << 30}, seconds{60, 60}, nothing{0, 0}, file{64 << 20, 64 << 20};
		::setrlimit(RLIMIT_DATA, &memory);
		::setrlimit(RLIMIT_CPU, &seconds);
		::setrlimit(RLIMIT_FSIZE, writes ? &file : &nothing);
		::setrlimit(RLIMIT_CORE, &nothing);
		const std::string bytes = work();
		for (std::string_view rest = bytes; !rest.empty();)
		{
			const ssize_t written = ::write(ends[1], rest.data(), rest.size());
			if (written <= 0)
				::_exit(1);
			rest.remove_prefix(written);
		}
		::_exit(0);
	}
	::close(ends[1]);
	if (child < 0)
	{
		::close(ends[0]);
		return false;
	}

	answer.clear();
	char part[65536];
	const u64 until = get_system_time() + 120'000'000;
	bool late = false;
	while (true)
	{
		pollfd wait{ends[0], POLLIN, 0};
		const u64 now = get_system_time();
		if (now >= until || answer.size() > 1u << 30)
		{
			late = true;
			::kill(child, SIGKILL);
			break;
		}
		if (::poll(&wait, 1, static_cast<int>((until - now) / 1000 + 1)) <= 0)
			continue;
		const ssize_t got = ::read(ends[0], part, sizeof(part));
		if (got <= 0)
			break;
		answer.append(part, got);
	}
	::close(ends[0]);
	int status = 0;
	::waitpid(child, &status, 0);
	return !late && status == 0;
}

const std::string& data_folder()
{
	// Asked for before the usual objects are made (early.cpp), and never destroyed
	static const std::string& folder = *new std::string([]() -> std::string
	{
		const char* own = std::getenv("PS3_POGUE_DATA");
		const char* shared = std::getenv("XDG_DATA_HOME");
		const char* home = std::getenv("HOME");
		std::string path = own && *own ? own : shared && *shared == '/' ? shared + "/pogue/runnerdata/ps3-pogue"s : (home ? home : "") + "/.local/share/pogue/runnerdata/ps3-pogue"s;
		if (path[0] != '/')
		{
			char* here = ::getcwd(nullptr, 0);
			path = std::string(here ? here : "") + "/" + path;
			std::free(here);
		}
		while (path.size() > 1 && path.back() == '/')
			path.pop_back();
		return path;
	}());
	return folder;
}

std::string firmware_version()
{
	const fs::file file(data_folder() + "/rpcs3/dev_flash/vsh/etc/version.txt");
	if (!file || file.size() > 65536)
		return {};
	// "release:04.9300:"
	const std::string text = file.to_string();
	const usz start = text.find("release:");
	if (start == umax)
		return {};
	std::string version = text.substr(start + 8, 5);
	if (version.starts_with('0'))
		version.erase(0, 1);
	return version;
}

void lock_data()
{
	static bool held = false;
	if (std::exchange(held, true))
		return;
	const std::string& folder = data_folder();
	if (!fs::create_path(folder + "/cache") || !fs::is_dir(folder + "/cache"))
		fail("data-folder", "nothing can be written in " + folder);

	const int lock = ::open((folder + "/lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
	if (lock < 0)
		fail("data-folder", "nothing can be written in " + folder);
	for (int tries = 0; ::flock(lock, LOCK_EX | LOCK_NB) != 0; tries++)
	{
		// The last game may still be ending
		if (tries == 20)
			fail("already-running", "another PlayStation 3 game is running, or being installed");
		::usleep(100'000);
	}

	clear_unfinished();
	if (fs::get_config_dir() != folder + "/rpcs3/")
		fail("data-folder", "RPCS3 would use " + fs::get_config_dir());
}

void open_data()
{
	lock_data();
	const std::string& folder = data_folder();

	// As RPCS3 does for itself: exact timers, and room for many files and locked memory
	::prctl(PR_SET_TIMERSLACK, 1, 0, 0, 0);
	const auto raise = [](int what, rlim_t wanted)
	{
		rlimit limit{};
		::getrlimit(static_cast<__rlimit_resource>(what), &limit);
		limit.rlim_cur = std::max(limit.rlim_cur, limit.rlim_max == RLIM_INFINITY ? wanted : std::min(wanted, limit.rlim_max));
		::setrlimit(static_cast<__rlimit_resource>(what), &limit);
	};
	raise(RLIMIT_NOFILE, 4096);
	raise(RLIMIT_MEMLOCK, 0x80000000);
	ensure(thread_ctrl::is_main());
	static_cast<void>(named_thread("", [](int) {}));

	// The log of the run before stays beside this one
	::rename((folder + "/log.txt").c_str(), (folder + "/log.old.txt").c_str());
	s_log = logs::make_file_listener(folder + "/log.txt", 64 * 1024 * 1024);
	crash::prepare(folder);
	// RPCS3 writes a compressed copy, which nobody may read until it is finished: not wanted
	fs::remove_file(folder + "/log.txt.gz");
	logs::stored_message version{pogue_log.always()}, system{pogue_log.always()};
	version.text = fmt::format("ps3-pogue " PS3_POGUE_VERSION ", RPCS3 %s", rpcs3::get_version().to_string());
	system.text = utils::get_system_info();
	logs::set_init({std::move(version), std::move(system)});
}

void start_core()
{
	Emu.SetHasGui(false);
	Emu.SetUsr("00000001");
	Emu.Init();
	rpcs3::utils::configure_logs(true);
}

// RPCS3 calls this when it can't go on
[[noreturn]] extern void report_fatal_error(std::string_view text, bool /*is_html*/ = false, bool /*include_help_text*/ = true)
{
	std::fprintf(stderr, "%.*s\n", static_cast<int>(text.size()), text.data());
	fail("crashed", text.substr(0, text.find('\n')));
}
