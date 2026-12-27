#include "stdafx.h"
#include "host.h"
#include "words.h"

#include "Emu/Audio/AudioBackend.h"
#include "Emu/Audio/Cubeb/CubebBackend.h"
#include "Emu/Audio/Cubeb/cubeb_enumerator.h"
#include "Emu/Audio/Null/NullAudioBackend.h"
#include "Emu/Audio/Null/null_enumerator.h"
#include "Emu/Cell/Modules/cellOskDialog.h"
#include "Emu/IdManager.h"
#include "Emu/Io/Null/NullKeyboardHandler.h"
#include "Emu/Io/Null/NullMouseHandler.h"
#include "Emu/Io/Null/null_camera_handler.h"
#include "Emu/Io/Null/null_music_handler.h"
#include "Emu/RSX/Core/RSXRendererFactory.h"
#include "Emu/RSX/GSFrameBase.h"
#include "Emu/System.h"
#include "Emu/VFS.h"
#include "Emu/emu_callbacks.h"
#include "Emu/localized_string_id.h"
#include "Emu/system_config.h"
#include "Emu/system_utils.hpp"
#include "Utilities/StrUtil.h"
#include "Utilities/Thread.h"
#include "util/video_source.h"

#include <climits>
#include <ctime>
#include <deque>
#include <mutex>
#include <stb_image.h>
#include <thread>

LOG_CHANNEL(pogue_log, "POGUE");

namespace audio
{
	extern void configure_audio(bool force_reset = false);
	extern void configure_rsxaudio();
}

namespace rsx::overlays
{
	extern void reset_performance_overlay();
	extern void reset_debug_overlay();
}

std::function<void()> g_while_waiting;
std::function<void()> g_wake_main;

namespace
{
	struct Work
	{
		std::function<void()> work;
		atomic_t<u32>* wake;
	};
	std::mutex s_mutex;
	std::deque<Work> s_waiting;

	// The texts of the console's windows, and in English RPCS3's others
	std::string text_of(localized_string_id id, const char* args)
	{
		std::string text = [&]() -> std::string
		{
			switch (id)
			{
#include "texts.inc"
			default: return {};
			}
		}();
		if (std::string shown = window_text(id); !shown.empty())
		{
			// RPCS3 logs some as they are shown
			pogue_log.notice("The console's window says: %s", text);
			text = std::move(shown);
		}
		return fmt::replace_all(text, "%0", args ? args : "");
	}

	std::u32string wide(std::string_view text)
	{
		std::u32string out;
		for (usz i = 0; i < text.size();)
		{
			const u8 c = text[i];
			const usz length = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc0 ? 2 : 1;
			char32_t code = length == 1 ? c : c & (0x7f >> length);
			for (usz k = 1; k < length && i + k < text.size(); k++)
				code = code << 6 | (text[i + k] & 0x3f);
			out += code;
			i += length;
		}
		return out;
	}

	std::string real_path(const std::string& path)
	{
		char* found = ::realpath(path.c_str(), nullptr);
		std::string out = found ? found : "";
		std::free(found);
		return out;
	}

	// "." and ".." taken out, for a path that needn't exist
	std::string tidy_path(std::string path)
	{
		std::string tail;
		while (path.size() > 1 && real_path(path).empty())
		{
			const usz slash = path.find_last_of('/');
			if (slash == umax)
				return path + tail;
			tail = path.substr(slash) + tail;
			path = slash ? path.substr(0, slash) : "/";
		}
		std::string out = real_path(path);
		if (out == "/")
			out.clear();
		for (const std::string& part : fmt::split(tail, {"/"}))
		{
			if (part == "..")
				out.erase(std::min(out.size(), out.find_last_of('/')));
			else if (!part.empty() && part != ".")
				out += "/" + part;
		}
		return out.empty() ? "/" : out;
	}

	bool image_info(const std::string& file, std::string& sub_type, s32& width, s32& height, s32& orientation)
	{
		int channels = 0;
		sub_type.clear();
		width = height = orientation = 0;
		if (!stbi_info(file.c_str(), &width, &height, &channels))
			return false;
		orientation = 1;
		return true;
	}

	bool scaled_image(const std::string& file, s32 most_width, s32 most_height, s32& width, s32& height, u8* out, bool fill)
	{
		int channels = 0;
		width = height = 0;
		if (most_width <= 0 || most_height <= 0 || !out)
			return false;
		s32 w = 0, h = 0;
		if (!stbi_info(file.c_str(), &w, &h, &channels) || w <= 0 || h <= 0 || s64{w} * h > 100'000'000)
			return false;
		const std::unique_ptr<u8, void (*)(void*)> pixels(stbi_load(file.c_str(), &w, &h, &channels, 4), stbi_image_free);
		if (!pixels)
			return false;
		width = w;
		height = h;
		if (fill || w > most_width || h > most_height)
		{
			const f64 scale = std::min(f64(most_width) / w, f64(most_height) / h);
			width = std::clamp<s32>(static_cast<s32>(w * scale), 1, most_width);
			height = std::clamp<s32>(static_cast<s32>(h * scale), 1, most_height);
		}
		// Each new pixel is the mean of those it covers
		for (s32 y = 0; y < height; y++)
		{
			const s32 top = static_cast<s32>(s64{y} * h / height), bottom = std::max(top + 1, static_cast<s32>(s64{y + 1} * h / height));
			for (s32 x = 0; x < width; x++)
			{
				const s32 left = static_cast<s32>(s64{x} * w / width), right = std::max(left + 1, static_cast<s32>(s64{x + 1} * w / width));
				u64 sum[4]{};
				for (s32 v = top; v < bottom; v++)
					for (s32 u = left; u < right; u++)
						for (int c = 0; c < 4; c++)
							sum[c] += pixels.get()[(s64{v} * w + u) * 4 + c];
				for (int c = 0; c < 4; c++)
					out[(s64{y} * width + x) * 4 + c] = static_cast<u8>(sum[c] / (u64(bottom - top) * u64(right - left)));
			}
		}
		return true;
	}

	std::string photo_path(std::string_view title)
	{
		std::string extension = ".png";
		if (const usz dot = title.find_last_of('.'); dot != umax)
		{
			extension = title.substr(dot);
			title = title.substr(0, dot);
		}
		const std::time_t now = std::time(nullptr);
		std::tm t{};
		::localtime_r(&now, &t);
		const std::string path = vfs::get(fmt::format("/dev_hdd0/photo/%04d/%02d/%02d/%s %02d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
			vfs::escape(title, true), t.tm_hour, t.tm_min, t.tm_sec));
		std::string suffix = extension;
		for (int i = 1; fs::is_file(path + suffix); i++)
			suffix = fmt::format(" %d%s", i, extension);
		return path + suffix;
	}
}

void on_main(std::function<void()> work, atomic_t<u32>* wake)
{
	if (thread_ctrl::is_main())
	{
		// It may wait for this next, and nobody else would do it
		work();
		if (wake)
			*wake = true;
		return;
	}
	{
		std::lock_guard lock(s_mutex);
		s_waiting.push_back({std::move(work), wake});
	}
	if (g_wake_main)
		g_wake_main();
}

void run_waiting()
{
	while (true)
	{
		Work next;
		{
			std::lock_guard lock(s_mutex);
			if (s_waiting.empty())
				return;
			next = std::move(s_waiting.front());
			s_waiting.pop_front();
		}
		next.work();
		if (next.wake)
		{
			*next.wake = true;
			next.wake->notify_one();
		}
	}
}

// RPCS3 waits with this; its name is from the interface it has
void qt_events_aware_op(int repeat_duration_ms, std::function<bool()> wrapped_op)
{
	const bool main = thread_ctrl::is_main();
	while (!wrapped_op())
	{
		if (main)
		{
			run_waiting();
			if (g_while_waiting)
				g_while_waiting();
		}
		if (repeat_duration_ms == 0)
			std::this_thread::yield();
		else
			std::this_thread::sleep_for(std::chrono::milliseconds(repeat_duration_ms));
	}
}

void common_callbacks()
{
	emu_callbacks& c = g_emu_callbacks;
	c.call_from_main_thread = [](std::function<void()> work, atomic_t<u32>* wake) { on_main(std::move(work), wake); };
	c.update_emu_settings = []
	{
		Emu.CallFromMainThread([]
		{
			if (!Emu.IsStopped())
				g_cfg.audio.provider.set(Emu.IsVsh() ? audio_provider::rsxaudio : audio_provider::cell_audio);
			audio::configure_audio();
			audio::configure_rsxaudio();
			rsx::overlays::reset_performance_overlay();
			rsx::overlays::reset_debug_overlay();
		});
	};
	c.save_emu_settings = [] {};
	c.init_kb_handler = [] { ensure(g_fxo->init<KeyboardHandlerBase, NullKeyboardHandler>(Emu.DeserialManager())); };
	c.init_mouse_handler = [] { ensure(g_fxo->init<MouseHandlerBase, NullMouseHandler>(Emu.DeserialManager())); };
	c.get_audio = []() -> std::shared_ptr<AudioBackend>
	{
		if (g_cfg.audio.renderer.get() != audio_renderer::null)
		{
			if (auto cubeb = std::make_shared<CubebBackend>(); cubeb->Initialized())
				return cubeb;
			pogue_log.error("There is no sound: Cubeb can't start");
		}
		return std::make_shared<NullAudioBackend>();
	};
	c.get_audio_enumerator = [](u64 renderer) -> std::shared_ptr<audio_device_enumerator>
	{
		if (static_cast<audio_renderer>(renderer) == audio_renderer::null)
			return std::make_shared<null_enumerator>();
		return std::make_shared<cubeb_enumerator>();
	};
	c.get_image_info = image_info;
	c.get_scaled_image = scaled_image;
	c.resolve_path = [](std::string_view path) { return real_path(std::string(path)); };
	c.resolve_path_may_not_exist = [](std::string_view path) { return tidy_path(std::string(path)); };
	c.get_font_dirs = []
	{
		std::vector<std::string> folders;
		if (const char* home = std::getenv("HOME"))
			folders = {home + "/.local/share/fonts/"s, home + "/.fonts/"s};
		folders.insert(folders.end(), {"/usr/local/share/fonts/", "/usr/share/fonts/"});
		return folders;
	};
	c.on_install_pkgs = [](const std::vector<std::string>& files, bool from_disc)
	{
		for (const std::string& file : files)
		{
			if (!rpcs3::utils::install_pkg(file, from_disc))
			{
				pogue_log.error("%s can't be installed", file);
				return false;
			}
		}
		return true;
	};
	c.enable_gamemode = [](bool) {};
	c.get_photo_path = photo_path;
	c.get_database_config = [](const std::string&) { return std::string(); };
	c.get_localized_string = text_of;
	c.get_localized_u32string = [](localized_string_id id, const char* args) { return wide(text_of(id, args)); };
	c.get_localized_setting = [](const cfg::_base*, u32) { return std::string(); };
	c.play_sound = [](const std::string&, std::optional<f32>) {};
	c.add_breakpoint = [](u32) {};
	c.check_microphone_permissions = [] {};
	c.make_video_source = [] { return nullptr; };
	c.get_camera_handler = []() -> std::shared_ptr<camera_handler_base> { return std::make_shared<null_camera_handler>(); };
	c.get_music_handler = []() -> std::shared_ptr<music_handler_base> { return std::make_shared<null_music_handler>(); };
	c.get_osk_dialog = []() -> std::shared_ptr<OskDialogBase> { return nullptr; };
	c.handle_taskbar_progress = [](s32, s32) {};
	c.enable_disc_eject = [](bool) {};
	c.enable_disc_insert = [](bool) {};
	c.on_run = [](bool) {};
	c.on_pause = [] {};
	c.on_resume = [] {};
	c.on_stop = [] {};
	c.on_ready = [] {};
	c.on_save_state_progress = [](std::shared_ptr<atomic_t<bool>>, stx::shared_ptr<utils::serial>, stx::atomic_ptr<std::string>*, std::shared_ptr<void>) {};
	c.on_missing_fw = [] { fail("no-firmware", "the PlayStation 3 firmware isn't installed"); };
	c.on_emulation_stop_no_response = [](std::shared_ptr<atomic_t<bool>> done, int)
	{
		if (!done || !*done)
			pogue_log.error("The game doesn't stop");
	};
	c.init_gs_render = [](utils::serial* ar) { rsx::create_render_thread(ar); };
	c.display_sleep_control_supported = [] { return false; };
	c.enable_display_sleep = [](bool) {};
}

void without_window()
{
	Emu.SetHeadless(true);
	common_callbacks();
	g_emu_callbacks.try_to_quit = [](bool, std::function<void()>) { return false; };
	g_emu_callbacks.close_gs_frame = [] {};
	g_emu_callbacks.get_gs_frame = [] { return std::unique_ptr<GSFrameBase>(); };
	g_emu_callbacks.replace_gs_frame = [] { return std::unique_ptr<GSFrameBase>(); };
	g_emu_callbacks.init_pad_handler = [](std::string_view) {};
}
