#include "stdafx.h"
#include "core/lan.h"
#include "crash.h"
#include "games.h"
#include "host.h"
#include "patches.h"
#include "script.h"
#include "settings.h"
#include "views.h"
#include "watch.h"
#include "window.h"
#include "words.h"

#include "Emu/RSX/GSFrameBase.h"
#include "Emu/RSX/RSXThread.h"
#include "Emu/System.h"
#include "Emu/emu_callbacks.h"
#include "Emu/system_config.h"
#include "Input/pad_thread.h"
#include "Utilities/Thread.h"

#include <csignal>
#include <ctime>
#include <thread>
#include <sys/resource.h>

LOG_CHANNEL(pogue_log, "POGUE");

extern void qt_events_aware_op(int repeat_duration_ms, std::function<bool()> wrapped_op);

namespace
{
	volatile std::sig_atomic_t s_asked_to_end = 0;

	void on_end_signal(int)
	{
		s_asked_to_end = 1;
		watch::end();
		// Whatever hangs, it doesn't outlive this
		::alarm(25);
	}

	[[noreturn]] void on_alarm(int)
	{
		::_exit(crash::is_failing() ? 1 : 0);
	}

	std::string safe_name(std::string name)
	{
		for (char& c : name)
			if (static_cast<u8>(c) < ' ' || c == '/' || c == '\\' || c == ':')
				c = ' ';
		return name.empty() ? "PlayStation 3" : name;
	}

	class Player final : public WindowHandler
	{
	public:
		explicit Player(Options options)
			: m_options(std::move(options))
		{
		}

		int run()
		{
			const std::vector<Game> games = games_at(m_options.path);
			if (games.size() > 1)
				fail("several-games", fmt::format("there are %d games at %s: choose one", games.size(), m_options.path));
			m_game = games[0];
			if (m_game.key == "missing")
				fail("no-key", "this disc image is encrypted, and its key file (.dkey or .key) isn't beside it");
			if (m_game.key == "invalid")
				fail("bad-key", "the key file beside this disc image belongs to another disc");
			if (m_game.boot.empty() && m_game.kind == "package")
				fail("not-installed", "this package has to be installed first");
			if (m_game.boot.empty())
				fail("damaged", "the game's program (EBOOT.BIN) is missing, or the copy isn't complete");
			if (firmware_version().empty())
				fail("no-firmware", "the PlayStation 3 firmware isn't installed");

			lock_data();
			const std::vector<std::string> patches = turn_on_patches(m_options.patches, m_game);
			open_data();
			for (const std::string& line : patches)
				pogue_log.notice("%s", line);
			watch::start();
			crash::handle_signals();
			std::signal(SIGALRM, on_alarm);
			std::signal(SIGTERM, on_end_signal);
			std::signal(SIGINT, on_end_signal);
			std::signal(SIGHUP, on_end_signal);

			// The window needs to know Vulkan or OpenGL, and the settings the display
			const std::vector<Card> cards = graphics_cards();
			for (const Card& card : cards)
				pogue_log.notice("Graphics card: %s, %d MB", card.name, card.memory >> 20);
			const std::string renderer = setting(m_options, "renderer");
			const bool opengl = renderer == "opengl" || (renderer == "auto" && cards.empty());
			// Wrong settings end it before anything is seen
			core_settings(m_options, cards, 1080);

			// Others in the network have to be able to tell this console from theirs
			const lan::Console console = lan::start(setting(m_options, "lan_play") == "on", setting(m_options, "internet") == "on", data_folder(), setting(m_options, "lan_peers"), setting(m_options, "player_name"));
			m_options.core.insert(m_options.core.begin(), {{"System/Console PSID", fmt::format("0x%016x%016x", static_cast<u64>(console.id >> 64), static_cast<u64>(console.id))}, {"System/System Name", console.name}});

			if (m_options.title.empty())
				m_options.title = m_game.name;
			const bool only = m_options.only_players || setting(m_options, "only_players") == "on";
			std::vector<std::string> given;
			for (const auto& [id, player] : m_options.players)
				given.push_back(id);
			window::open(m_options.title, m_options.windowed, opengl, only ? &given : nullptr, *this);
			window::set_icon(m_game.icon);
			g_wake_main = window::wake;
			g_game_ended = []
			{
				pogue_log.notice("The game has ended");
				// The system closes it only after it has all the memory back, which can take a while
				window::hide();
				leave(0);
			};
			set_loading_text({m_options.title, m_options.wait_text.empty() ? wait_text() : m_options.wait_text, m_options.progress});
			script::open({[this](const std::string& file, int width) { shot(file, width); }, [this] { quit(); }, [this] { report(); }});
			m_input.start(m_options.players, setting(m_options, "rumble") == "on", setting(m_options, "motion") == "on", only, SDL_GetHintBoolean(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, false));

			const std::string config = core_settings(m_options, cards, window::display_height());
			const std::string config_file = data_folder() + "/settings.yml";
			if (fs::pending_file file(config_file); !file.file || file.file.write(config.data(), config.size()) != config.size() || !file.commit())
				fail("data-folder", config_file + " can't be written");

			callbacks();
			Emu.SetSupportedRenderers({video_renderer::null, video_renderer::vulkan, video_renderer::opengl});
			Emu.SetDefaultRenderer(opengl ? video_renderer::opengl : video_renderer::vulkan);
			if (!cards.empty())
				Emu.SetDefaultGraphicsAdapter(cards[0].name);
			start_core();
			window::turn(0);
			g_while_waiting = [this]
			{
				if (std::exchange(s_asked_to_end, 0))
					quit();
				window::turn(0);
			};

			Emu.SetForceBoot(true);
			if (const game_boot_result result = Emu.BootGame(m_game.boot, "", false, cfg_mode::config_override, config_file); result != game_boot_result::no_errors)
				boot_failed(result);
			start_volume();
			loop();
		}

		// ---- the window's

		void quit() override
		{
			if (m_quitting)
				return;
			m_quitting = SDL_GetTicks();
			pogue_log.notice("Ending the game");
			keep_volume();
			pogue_overlay_close(window::overlay());
			watch::end();
			if (Emu.IsStopped())
				leave(0);
			if (Emu.IsPaused())
				Emu.Resume();
			Emu.GracefulShutdown(true, true);
		}

		void pause(bool paused) override
		{
			m_want_paused = paused;
			follow_pause();
		}

		void volume(int percent) override
		{
			g_cfg.audio.volume.set(percent);
			if (m_options.settings.contains("volume"))
				return;
			// Kept once it has stood for a moment: every step of the slider comes here, and the disk is slow
			m_volume = percent;
			m_volume_at = SDL_GetTicks();
		}

		void keep_volume()
		{
			if (const int percent = std::exchange(m_volume, -1); percent >= 0)
				if (fs::pending_file file(data_folder() + "/volume"); file.file && file.file.write(std::to_string(percent)))
					file.commit();
		}

		bool takes(const SDL_Event& event) override
		{
			return m_input.takes(event);
		}

		void focus_lost() override
		{
			m_input.focus_lost();
		}

		void game_event(const SDL_Event& event) override
		{
			m_input.event(event);
		}

		void events_done() override
		{
			m_input.turned();
		}

		void menu(bool open) override
		{
			if (std::exchange(m_menu, open) != open)
				pogue_log.notice("The menu is %s", open ? "open" : "closed");
			m_input.release();
			if (!open)
				m_input.look_again();
		}

		void screenshot() override
		{
			const char* folder = SDL_GetUserFolder(SDL_FOLDER_SCREENSHOTS);
			if (!folder)
				folder = SDL_GetUserFolder(SDL_FOLDER_PICTURES);
			const std::string where = folder ? folder : data_folder() + "/screenshots/";
			const std::time_t now = std::time(nullptr);
			std::tm t{};
			::localtime_r(&now, &t);
			char stamp[32];
			std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H-%M-%S", &t);
			save_picture(where + "/" + safe_name(m_options.title) + " " + stamp + ".png", 0, true);
		}

	private:
		void callbacks()
		{
			common_callbacks();
			emu_callbacks& c = g_emu_callbacks;
			c.try_to_quit = [](bool force, std::function<void()>)
			{
				// The game has ended by itself, or as it was asked to
				if (force)
					leave(0);
				return false;
			};
			c.close_gs_frame = [] {};
			c.get_gs_frame = [] { return window::make_frame(); };
			c.replace_gs_frame = [] { return window::make_frame(); };
			c.init_pad_handler = [](std::string_view title_id)
			{
				ensure(g_fxo->init<named_thread<pad_thread>>(nullptr, nullptr, title_id));
				qt_events_aware_op(0, [] { return !!pad::g_started; });
			};
			c.display_sleep_control_supported = [] { return true; };
			c.enable_display_sleep = [](bool allowed)
			{
				on_main([allowed] { allowed ? SDL_EnableScreenSaver() : SDL_DisableScreenSaver(); });
			};
		}

		[[noreturn]] void boot_failed(game_boot_result result)
		{
			switch (result)
			{
			case game_boot_result::firmware_missing: fail("no-firmware", "the PlayStation 3 firmware isn't installed");
			case game_boot_result::firmware_version: fail("old-firmware", "this game needs firmware " + m_game.firmware + ", and " + firmware_version() + " is installed");
			case game_boot_result::decryption_error: fail("no-licence", "the game's program can't be decrypted: its licence file (.rap or .edat) is missing, or it is damaged");
			case game_boot_result::disc_key_missing: fail("no-key", "this disc image is encrypted, and its key file (.dkey or .key) isn't beside it");
			case game_boot_result::disc_key_invalid: fail("bad-key", "the key file beside this disc image belongs to another disc");
			case game_boot_result::unsupported_disc_type: fail("not-playstation", "this kind of disc isn't a PlayStation 3 game");
			case game_boot_result::file_creation_error: fail("data-folder", "nothing can be written in " + data_folder());
			case game_boot_result::install_failed: fail("install-failed", "what comes with the game couldn't be installed: the disk may be full");
			case game_boot_result::invalid_file_or_folder:
			case game_boot_result::invalid_bdvd_folder:
			case game_boot_result::nothing_to_boot:
			case game_boot_result::wrong_disc_location: fail("damaged", "the game is damaged or incomplete");
			default: fail("core-failed", fmt::format("the game can't be started: %s", result));
			}
		}

		void start_volume()
		{
			int percent = 100;
			if (const auto wanted = m_options.settings.find("volume"); wanted != m_options.settings.end())
				percent = std::atoi(wanted->second.c_str());
			else if (const fs::file file(data_folder() + "/volume"); file && file.size() < 8)
				percent = std::clamp(std::atoi(file.to_string().c_str()), 0, 100);
			g_cfg.audio.volume.set(percent);
			pogue_overlay_set_volume(window::overlay(), percent);
		}

		void follow_pause()
		{
			if (m_quitting)
				return;
			// A game that is only starting can't be paused: it is as soon as it runs
			// The others in a match don't wait
			if (m_want_paused && Emu.IsRunning() && !lan::in_match())
				m_paused = Emu.Pause(false, false);
			else if (!m_want_paused && m_paused)
			{
				m_paused = false;
				if (Emu.IsPaused())
					Emu.Resume();
			}
		}

		void save_picture(const std::string& path, int width, bool tell)
		{
			window::take_picture([path, width, tell](std::vector<u8>&& rgba, u32 w, u32 h)
			{
				// Compressing it takes a while: not on the thread that draws
				std::thread([path, width, tell, w, h, rgba = std::move(rgba)]() mutable
				{
					SDL_Surface* picture = SDL_CreateSurfaceFrom(static_cast<int>(w), static_cast<int>(h), SDL_PIXELFORMAT_RGBA32, rgba.data(), static_cast<int>(w * 4));
					if (picture && width)
					{
						SDL_Surface* small = SDL_ScaleSurface(picture, width, static_cast<int>(u64{h} * width / w), SDL_SCALEMODE_LINEAR);
						SDL_DestroySurface(picture);
						picture = small;
					}
					fs::create_path(path.substr(0, path.find_last_of('/')));
					const bool worked = picture && SDL_SavePNG(picture, path.c_str());
					SDL_DestroySurface(picture);
					if (!worked)
						pogue_log.error("The picture can't be written: %s", path);
					if (tell)
						on_main([worked] { pogue_overlay_screenshot_result(window::overlay(), worked); });
				}).detach();
			});
			refresh_layers();
		}

		void shot(const std::string& file, int width)
		{
			save_picture(file, width, false);
		}

		// For measuring: what was shown, drawn and used since the last time
		void report()
		{
			rusage used{};
			::getrusage(RUSAGE_SELF, &used);
			const f64 now = SDL_GetTicks() / 1000.;
			const f64 cpu = used.ru_utime.tv_sec + used.ru_stime.tv_sec + (used.ru_utime.tv_usec + used.ru_stime.tv_usec) / 1e6;
			const u64 shown = window::pictures();
			const auto renderer = rsx::get_current_renderer();
			const u64 drawn = renderer ? +renderer->display_ctrl().get_flip_index() : 0;
			const f64 time = std::max(now - m_report_time, 0.001);
			const std::string line = fmt::format("report: %.1f pictures a second, %.1f shown, processor %.0f %%, memory %d MB, over %.1f s",
				(drawn - m_report_drawn) / time, (shown - m_report_shown) / time, (cpu - m_report_cpu) / time * 100, used.ru_maxrss / 1024, time);
			pogue_log.notice("%s", line);
			std::fprintf(stderr, "%s\n", line.c_str());
			m_report_time = now;
			m_report_cpu = cpu;
			m_report_shown = shown;
			m_report_drawn = drawn;
		}

		[[noreturn]] void loop()
		{
			while (true)
			{
				run_waiting();
				// The compiler's own stop isn't the game's: only once it draws does a script's time count
				const auto renderer = rsx::get_current_renderer();
				const bool draws = renderer && renderer->display_ctrl().get_flip_index() > 0;
				if (draws && !std::exchange(m_drew, true))
					pogue_log.notice("The game draws");
				script::turn(Emu.IsRunning() && draws && !is_loading());
				if (std::exchange(s_asked_to_end, 0))
					quit();
				// Often only while something moves that the player sees, or a test counts the time: what happens wakes it anyway
				window::turn(window::menu_open() || script::active() ? 4 : 16);
				follow_pause();
				if (m_volume >= 0 && SDL_GetTicks() - m_volume_at >= 500)
					keep_volume();
				// RPCS3 leaves the picture standing for a debugger. Nobody can go on from there.
				if (!m_quitting && Emu.GetStatus(false) == system_state::frozen)
					fail("game-crashed", "the game itself crashed in the emulator");
			}
		}

		Options m_options;
		Game m_game;
		Input m_input;
		u64 m_quitting = 0;
		bool m_drew = false, m_menu = false;
		bool m_want_paused = false, m_paused = false;
		int m_volume = -1; // not kept yet
		u64 m_volume_at = 0;
		f64 m_report_time = 0, m_report_cpu = 0;
		u64 m_report_shown = 0, m_report_drawn = 0;
	};
}

int command_launch(Options options)
{
	Player player(std::move(options));
	return player.run();
}
