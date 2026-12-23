#include "stdafx.h"
#include "window.h"
#include "host.h"
#include "views.h"

#include "Emu/RSX/GSFrameBase.h"
#include "Emu/RSX/Utils/rsx_utils.h"
#include "Emu/System.h"
#include "Emu/system_config.h"
#include "Utilities/Thread.h"

#include <mutex>

LOG_CHANNEL(pogue_log, "POGUE");

extern atomic_t<bool> g_game_window_focused;
extern atomic_t<bool> g_user_asked_for_screenshot;

namespace
{
	SDL_Window* s_window = nullptr;
	PogueOverlay* s_overlay = nullptr;
	PogueOverlaySDL3* s_helper = nullptr;
	WindowHandler* s_handler = nullptr;
	Uint32 s_wake_event = 0;
	bool s_opengl = false;
	bool s_in_turn = false;

	atomic_t<int> s_width{1280}, s_height{720};
	atomic_t<f64> s_rate{60.};
	atomic_t<u64> s_pictures{0};

	std::mutex s_picture_mutex;
	std::function<void(std::vector<u8>&&, u32, u32)> s_picture_done;

	// OpenGL: the first context belongs to nobody, so that all others can share with it at any time
	SDL_GLContext s_first_context = nullptr;
	SDL_Window* s_first_window = nullptr;

	struct Context
	{
		SDL_GLContext context = nullptr;
		SDL_Window* window = nullptr; // its own, hidden; null: the game's
	};

	void read_window()
	{
		int width = 0, height = 0;
		SDL_GetWindowSizeInPixels(s_window, &width, &height);
		if (width > 0 && height > 0)
		{
			if (s_width != width || s_height != height)
				pogue_log.notice("The window is %d x %d", width, height);
			s_width = width;
			s_height = height;
		}
		if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(s_window)); mode && mode->refresh_rate > 1)
			s_rate = mode->refresh_rate;
	}

	void one_event(const SDL_Event& event)
	{
		if (event.type == s_wake_event)
			return;
		if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST && event.window.windowID == SDL_GetWindowID(s_window))
			read_window();
		if (pogue_overlay_sdl3_event(s_helper, &event))
			return;
		switch (event.type)
		{
		case SDL_EVENT_QUIT:
			s_handler->quit();
			return;
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
			if (event.window.windowID == SDL_GetWindowID(s_window))
				s_handler->quit();
			return;
		case SDL_EVENT_WINDOW_FOCUS_LOST:
			// Keys that are let go elsewhere aren't told
			s_handler->menu(window::menu_open());
			return;
		case SDL_EVENT_KEY_DOWN:
			if (event.key.scancode == SDL_SCANCODE_F11 || (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT)))
			{
				if (!event.key.repeat)
					SDL_SetWindowFullscreen(s_window, !(SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN));
				return;
			}
			break;
		default:
			break;
		}
		s_handler->game_event(event);
	}

	class Frame final : public GSFrameBase
	{
	public:
		void close() override {}
		void reset() override {}
		video_renderer renderer() const override { return s_opengl ? video_renderer::opengl : video_renderer::vulkan; }
		bool shown() override { return true; }
		void hide() override {}
		void show() override {}
		void toggle_fullscreen() override {}

		draw_context_t make_context() override
		{
			if (!s_first_context)
				return nullptr; // Vulkan
			auto made = std::make_unique<Context>();
			Emu.BlockingCallFromMainThread([&]
			{
				if (m_main_made)
					made->window = SDL_CreateWindow("ps3-pogue", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
				m_main_made = true;
				SDL_Window* target = made->window ? made->window : s_window;
				SDL_GL_MakeCurrent(s_first_window, s_first_context);
				SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
				made->context = SDL_GL_CreateContext(target);
				SDL_GL_MakeCurrent(nullptr, nullptr);
			}, false);
			if (!made->context)
				fail("no-graphics", "OpenGL 4.3 doesn't work on this computer: "s + SDL_GetError());
			return made.release();
		}

		void set_current(draw_context_t context) override
		{
			const auto c = static_cast<Context*>(context);
			if (!c)
				return;
			if (!SDL_GL_MakeCurrent(c->window ? c->window : s_window, c->context))
				fmt::throw_exception("OpenGL: %s", SDL_GetError());
			SDL_GL_SetSwapInterval(0);
		}

		void delete_context(draw_context_t context) override
		{
			// They go with the program: a window can only be destroyed on the main thread, which may be waiting for this one
			SDL_GL_MakeCurrent(nullptr, nullptr);
			delete static_cast<Context*>(context);
		}

		void flip(draw_context_t context, bool skip_frame) override
		{
			if (skip_frame)
				return;
			s_pictures++;
			if (s_opengl)
				if (const auto c = static_cast<Context*>(context); c && !c->window)
					SDL_GL_SwapWindow(s_window);
		}

		int client_width() override { return s_width; }
		int client_height() override { return s_height; }
		f64 client_display_rate() override { return s_rate; }
		bool has_alpha() override { return false; }

		display_handle_t handle() const override
		{
			const SDL_PropertiesID props = SDL_GetWindowProperties(s_window);
			if (void* display = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr))
				return std::pair{static_cast<wl_display*>(display), static_cast<wl_surface*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr))};
			return std::pair{static_cast<Display*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr)), static_cast<Window>(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0))};
		}

		bool can_consume_frame() const override { return false; }
		void present_frame(std::vector<u8>&&, u32, u32, u32, bool) const override {}

		void take_screenshot(std::vector<u8>&& data, u32 width, u32 height, bool is_bgra) override
		{
			std::function<void(std::vector<u8>&&, u32, u32)> done;
			{
				std::lock_guard lock(s_picture_mutex);
				done = std::move(s_picture_done);
				s_picture_done = nullptr;
			}
			if (!done || data.size() < usz{4} * width * height)
				return;
			for (usz i = 0; i + 3 < data.size(); i += 4)
			{
				if (is_bgra)
					std::swap(data[i], data[i + 2]);
				data[i + 3] = 255;
			}
			done(std::move(data), width, height);
		}

		void update_title(double) override {}

	private:
		bool m_main_made = false;
	};
}

namespace window
{
	void open(const std::string& title, bool windowed, bool opengl, WindowHandler& handler)
	{
		s_handler = &handler;
		s_opengl = opengl;
		SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
		SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "0");
		SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
		SDL_SetAppMetadata("ps3-pogue", PS3_POGUE_VERSION, "ps3-pogue");
		if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
			fail("no-window", "no window can be opened: "s + SDL_GetError());
		if (const std::string_view driver = SDL_GetCurrentVideoDriver(); driver != "wayland" && driver != "x11")
			fail("no-window", "no window can be opened: neither Wayland nor X11 is there");
		if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
			pogue_log.error("The controllers can't be read: %s", SDL_GetError());
		s_wake_event = SDL_RegisterEvents(1);

		PogueOverlaySettings settings;
		pogue_overlay_settings_init(&settings);
		if (!title.empty())
			settings.title = title.c_str();
		s_overlay = pogue_overlay_new(&settings);

		SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (opengl ? SDL_WINDOW_OPENGL : SDL_WINDOW_VULKAN) | pogue_overlay_sdl3_window_flags(s_overlay);
		if (!windowed)
			flags |= SDL_WINDOW_FULLSCREEN;
		if (opengl)
		{
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
			SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
			SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
			SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 0);
		}
		// Three quarters of the display, in the console's shape
		int width = 1280, height = 720;
		SDL_Rect room{};
		if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &room) && room.w > 0 && room.h > 0)
		{
			height = std::max(std::min(room.h * 3 / 4, room.w * 3 / 4 * 9 / 16), 360);
			width = height * 16 / 9;
		}
		s_window = SDL_CreateWindow(title.empty() ? "PlayStation 3" : title.c_str(), width, height, flags);
		if (!s_window)
			fail("no-window", "no window can be opened: "s + SDL_GetError());
		if (opengl)
		{
			s_first_window = SDL_CreateWindow("ps3-pogue", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
			s_first_context = s_first_window ? SDL_GL_CreateContext(s_first_window) : nullptr;
			if (!s_first_context)
				fail("no-graphics", "OpenGL 4.3 doesn't work on this computer: "s + SDL_GetError());
			SDL_GL_MakeCurrent(nullptr, nullptr);
		}
		s_helper = pogue_overlay_sdl3_attach(s_overlay, s_window);
		read_window();
		pogue_overlay_set_screenshot(s_overlay, true);
		// We read the controllers only while the window has the input, so RPCS3 needn't ask
		g_game_window_focused = true;
	}

	void set_title(const std::string& title)
	{
		SDL_SetWindowTitle(s_window, title.c_str());
		pogue_overlay_set_title(s_overlay, title.c_str());
	}

	void turn(int wait)
	{
		if (!s_window || s_in_turn)
			return;
		s_in_turn = true;
		SDL_Event event;
		if (wait > 0 ? SDL_WaitEventTimeout(&event, wait) : SDL_PollEvent(&event))
		{
			do
				one_event(event);
			while (SDL_PollEvent(&event));
		}
		pogue_overlay_sdl3_update(s_helper);
		PogueOverlayAction action;
		while (pogue_overlay_sdl3_next_action(s_helper, &action))
		{
			switch (action.type)
			{
			case POGUE_OVERLAY_MENU_OPENED: s_handler->menu(true); break;
			case POGUE_OVERLAY_MENU_CLOSED: s_handler->menu(false); break;
			case POGUE_OVERLAY_SET_PAUSED: s_handler->pause(action.a != 0); break;
			case POGUE_OVERLAY_SET_VOLUME: s_handler->volume(action.a); break;
			case POGUE_OVERLAY_SCREENSHOT: s_handler->screenshot(); break;
			case POGUE_OVERLAY_QUIT: s_handler->quit(); break;
			default: break;
			}
		}
		{
			// RPCS3 forgets it if it happens to draw without a picture of the game's
			std::lock_guard lock(s_picture_mutex);
			if (s_picture_done && !g_user_asked_for_screenshot)
				g_user_asked_for_screenshot = true;
		}
		s32 x = 0, y = 0, width = 0, height = 0;
		pogue_overlay_picture_rect(s_overlay, &x, &y, &width, &height);
		rsx::g_picture_top = std::max(y, 0);
		PogueOverlayLayer layers[POGUE_OVERLAY_LAYER_COUNT];
		show_layers(layers, pogue_overlay_layers(s_overlay, layers));
		refresh_layers();
		s_in_turn = false;
	}

	void wake()
	{
		if (!s_wake_event)
			return;
		SDL_Event event{};
		event.type = s_wake_event;
		SDL_PushEvent(&event);
	}

	void hide()
	{
		SDL_HideWindow(s_window);
		SDL_PumpEvents();
	}

	bool menu_open()
	{
		return pogue_overlay_has_input(s_overlay);
	}

	PogueOverlay* overlay()
	{
		return s_overlay;
	}

	SDL_Window* sdl()
	{
		return s_window;
	}

	int display_height()
	{
		const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
		return mode ? static_cast<int>(mode->h * (mode->pixel_density > 0 ? mode->pixel_density : 1.f)) : 1080;
	}

	std::unique_ptr<GSFrameBase> make_frame()
	{
		return std::make_unique<Frame>();
	}

	void take_picture(std::function<void(std::vector<u8>&&, u32, u32)> done)
	{
		{
			std::lock_guard lock(s_picture_mutex);
			s_picture_done = std::move(done);
		}
		g_user_asked_for_screenshot = true;
	}

	u64 pictures()
	{
		return s_pictures;
	}
}
