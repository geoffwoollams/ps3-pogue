#include "stdafx.h"
#include "common.h"
#include "pogue_update.h"

#include "rpcs3_version.h"

#include <csignal>
#include <fstream>
#include <iostream>

namespace
{
	constexpr const char* usage_text =
		"usage:\n"
		"  ps3-pogue info PATH [--icons FOLDER]     the games at PATH, as JSON, without starting them\n"
		"  ps3-pogue firmware [PATH] [--progress]   installs a PS3UPDAT.PUP; without PATH says which is installed\n"
		"  ps3-pogue install PATH [--progress]      installs a .pkg: an update, extra content or a game\n"
		"  ps3-pogue patches PATH [--all]           RPCS3's patches for the game at PATH, as JSON; --all: other versions' too\n"
		"  ps3-pogue settings [--all]               what --set takes, as JSON; --all: RPCS3's own too\n"
		"  ps3-pogue controllers                    the controllers plugged in, as JSON\n"
		"  ps3-pogue launch PATH [OPTION]...        shows the game, returns when it ends\n"
		"      --title NAME          the window's title\n"
		"      --player DEVICE=N     gives a controller's id, or keyboard, to player N; the rest are player 1's\n"
		"      --only-players        the rest are ignored; those named are heard while another window is in front\n"
		"      --windowed            starts in a window rather than full screen\n"
		"      --set NAME=VALUE      a setting\n"
		"      --recommended FILE    RPCS3's settings for this game (YAML), under those of --set\n"
		"      --patch NAME          turns a patch on; once for each\n"
		"      --patch-value NAME=VALUE   one of the values of the patch named last\n"
		"      --wait-text TEXT      what is shown while the game is made ready\n"
		"      --progress            says how far that is, a line of JSON each time\n"
		"  ps3-pogue version\n"
		"  ps3-pogue update                         gets the newest release and puts it in this one's place\n";

	[[noreturn]] void usage(const std::string& problem = {})
	{
		if (!problem.empty())
			std::cerr << "ps3-pogue: " << problem << "\n";
		std::cerr << usage_text;
		std::exit(2);
	}

	std::pair<std::string, std::string> halves(const std::string& text, char at, bool last, const char* what)
	{
		const usz position = last ? text.rfind(at) : text.find(at);
		if (position == umax || position == 0)
			usage(std::string(what) + " needs the form NAME=VALUE, not " + text);
		return {text.substr(0, position), text.substr(position + 1)};
	}
}

int main(int argc, char** argv)
{
	fs::get_config_dir();
	fs::get_cache_dir();
	restore_environment();
	std::signal(SIGPIPE, SIG_IGN);
	std::vector<std::string> args(argv + 1, argv + argc);
	if (args.empty())
		usage();

	const std::string command = args[0];
	if (command == "update" && argc == 2)
	{
		PogueUpdate update{};
		update.name = "ps3-pogue";
		update.version = PS3_POGUE_VERSION;
		leave(pogue_update(&update));
	}
	Options options;
	std::string path, icons;
	bool all = false;

	for (usz i = 1; i < args.size(); i++)
	{
		const std::string& arg = args[i];
		const bool launch = command == "launch";
		const auto value = [&]() -> const std::string&
		{
			if (++i >= args.size())
				usage(arg + " needs something after it");
			return args[i];
		};

		if (arg == "--progress" && (launch || command == "firmware" || command == "install"))
			options.progress = true;
		else if (arg == "--icons" && command == "info")
			icons = value();
		else if (arg == "--all" && (command == "settings" || command == "patches"))
			all = true;
		else if (arg == "--title" && launch)
			options.title = value();
		else if (arg == "--windowed" && launch)
			options.windowed = true;
		else if (arg == "--wait-text" && launch)
			options.wait_text = value();
		else if (arg == "--recommended" && launch)
		{
			const std::string& file = value();
			std::ifstream f(file); // it may be a pipe
			options.recommended.resize(1024 * 1024);
			if (!f)
				fail("missing", file + " can't be read");
			f.read(options.recommended.data(), options.recommended.size());
			options.recommended.resize(f.gcount());
		}
		else if (arg == "--patch" && launch)
		{
			options.patches.push_back({value(), {}});
		}
		else if (arg == "--patch-value" && launch)
		{
			if (options.patches.empty())
				usage("--patch-value belongs after its --patch");
			options.patches.back().values.push_back(halves(value(), '=', false, "--patch-value"));
		}
		else if (arg == "--player" && launch)
		{
			const auto [device, number] = halves(value(), '=', true, "--player");
			if (number.size() != 1 || number[0] < '1' || number[0] > '7')
				fail("bad-player", "a PlayStation 3 has players 1 to 7, not " + number);
			options.players.emplace_back(device, number[0] - '0');
		}
		else if (arg == "--only-players" && launch)
			options.only_players = true;
		else if (arg == "--set" && launch)
		{
			const auto [name, text] = halves(value(), '=', false, "--set");
			if (name.starts_with("core."))
				options.core.emplace_back(name.substr(5), text);
			else
				options.settings[name] = text;
		}
		else if (arg.starts_with("--") && arg != "--")
			usage("unknown option " + arg);
		else if (path.empty() && command != "controllers" && command != "settings" && command != "version")
			path = arg;
		else
			usage("one thing too many: " + arg);
	}

	const auto needs_path = [&]
	{
		if (path.empty())
			usage(command + " needs a path");
		// RPCS3 changes nothing about a relative path, but the log is easier to read with a whole one
		if (path[0] != '/')
		{
			char* folder = ::getcwd(nullptr, 0);
			path = std::string(folder ? folder : ".") + "/" + path;
			std::free(folder);
		}
		while (path.size() > 1 && path.back() == '/')
			path.pop_back();
		if (!fs::exists(path))
			fail("missing", path + " isn't there");
	};

	if (command == "version")
	{
		say("ps3-pogue " PS3_POGUE_VERSION " (RPCS3 " + rpcs3::get_version().to_string() + ")\n");
		leave(0);
	}
	if (command == "settings")
		return command_settings(all);
	if (command == "controllers")
		return command_controllers();
	if (command == "info")
	{
		needs_path();
		return command_info(path, icons);
	}
	if (command == "patches")
	{
		needs_path();
		return command_patches(path, all);
	}
	if (command == "firmware")
	{
		if (!path.empty())
			needs_path();
		return command_firmware(path, options.progress);
	}
	if (command == "install")
	{
		needs_path();
		return command_install(path, options.progress);
	}
	if (command == "launch")
	{
		needs_path();
		options.path = path;
		return command_launch(std::move(options));
	}
	usage("unknown command " + command);
}
