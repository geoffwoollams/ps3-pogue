#include "stdafx.h"
#include "window.h"
#include "host.h"
#include "views.h"

#include "Emu/RSX/GSFrameBase.h"
#include "Emu/RSX/Utils/rsx_utils.h"
#include "Emu/System.h"
#include "Emu/system_config.h"
#include "Utilities/Thread.h"

#include <X11/Xlib.h>
#include <SDL3/SDL_system.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <span>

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
	Window s_parent = 0; // the X11 window of another program that ours is a part of; 0: none
	XID s_x_window = 0; // ours in it
	bool s_bad_parent = false;
	std::atomic<bool> s_window_gone = false;

	atomic_t<int> s_width{1280}, s_height{720};
	atomic_t<f64> s_rate{60.};
	atomic_t<u64> s_pictures{0};

	std::mutex s_events_mutex; // held while the window's events are dealt with
	std::atomic<u64> s_turned = 0;
	constexpr u64 mouse_idle = 3000; // ms without a movement until the pointer goes
	u64 s_mouse_at = 0;
	f32 s_mouse_y = -1; // in the window's own units; -1: it hasn't moved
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

	// POGUE_WINDOW_PARENT: its number, decimal
	void read_parent()
	{
		const char* text = std::getenv("POGUE_WINDOW_PARENT");
		if (!text || !*text)
			return;
		const char* end = text + std::strlen(text);
		if (const auto [rest, problem] = std::from_chars(text, end, s_parent); problem != std::errc{} || rest != end || !s_parent)
			fail("no-window", "POGUE_WINDOW_PARENT isn't the number of a window: "s + text);
		SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
		SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
	}

	// With the other program's window ours goes too. Then the game ends as if it had been asked to; X calls, from any thread and on
	// any connection, may fail until it has. Nothing of X may be called here
	void window_gone()
	{
		if (!s_window_gone.exchange(true))
			::kill(::getpid(), SIGTERM);
	}

	// Xlib's own handler ends the program for any error, such as SDL's question about a screen that has just been unplugged
	int on_x_error(Display*, XErrorEvent* event)
	{
		static std::atomic<int> told = 0;
		// Only these say that it is gone: others name it too, such as BadMatch while its owner is hidden
		if (event->resourceid == s_x_window && (event->error_code == BadWindow || event->error_code == BadDrawable))
			window_gone();
		else if (!s_window_gone && told < 5 && told++ < 5)
			pogue_log.warning("X11 error %d, request %d.%d, about 0x%x", event->error_code, event->request_code, event->minor_code, event->resourceid);
		return 0;
	}

	bool x_event(void*, XEvent* event)
	{
		if (event->type == DestroyNotify && event->xdestroywindow.window == s_x_window)
			window_gone();
		return true;
	}

	// Its owner gives our window its place and size as it is shown, and whenever that changes. It has the keyboard's focus to give too
	void enter_parent()
	{
		const SDL_PropertiesID props = SDL_GetWindowProperties(s_window);
		const auto display = static_cast<Display*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
		if (!display)
			fail("no-window", "POGUE_WINDOW_PARENT needs X11");
		XSync(display, False);
		XSetErrorHandler([](Display*, XErrorEvent*) { s_bad_parent = true; return 0; });
		s_x_window = static_cast<XID>(SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0));
		XReparentWindow(display, s_x_window, s_parent, 0, 0);
		XSync(display, False);
		XSetErrorHandler(on_x_error);
		SDL_SetX11EventHook(x_event, nullptr);
		if (s_bad_parent)
			fail("no-window", fmt::format("there is no window %d to be a part of", s_parent));
		SDL_ShowWindow(s_window);
	}

	void one_event(const SDL_Event& event)
	{
		if (event.type == s_wake_event)
			return;
		if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST && event.window.windowID == SDL_GetWindowID(s_window))
			read_window();
		// The pointer is the window's, also for a copy that isn't given the keyboard and the mouse
		if (event.type == SDL_EVENT_MOUSE_MOTION && event.motion.windowID == SDL_GetWindowID(s_window))
		{
			s_mouse_at = SDL_GetTicks();
			s_mouse_y = event.motion.y;
		}
		if (!s_handler->takes(event) || pogue_overlay_sdl3_event(s_helper, &event))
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
			s_handler->focus_lost();
			return;
		case SDL_EVENT_KEY_DOWN:
			if (event.key.scancode == SDL_SCANCODE_F11 || (event.key.scancode == SDL_SCANCODE_RETURN && (event.key.mod & SDL_KMOD_ALT)))
			{
				if (!event.key.repeat && !s_parent)
					SDL_SetWindowFullscreen(s_window, !(SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN));
				return;
			}
			break;
		default:
			break;
		}
		s_handler->game_event(event);
	}

	// The overlay shows the pointer over its menu and title bar, but leaves it there for the rest of the time. After the overlay's
	// update: on the thread that handles the events, as SDL wants
	void show_or_hide_pointer()
	{
		if (SDL_GetTicks() - s_mouse_at <= mouse_idle)
		{
			if (!SDL_CursorVisible())
				SDL_ShowCursor();
			return;
		}
		// It stays over the open menu, and on the title bar of a window. In full screen the bar leaves by itself before this
		if (!SDL_CursorVisible() || pogue_overlay_has_input(s_overlay) ||
			(!(SDL_GetWindowFlags(s_window) & SDL_WINDOW_FULLSCREEN) && s_mouse_y >= 0 &&
				s_mouse_y * SDL_GetWindowPixelDensity(s_window) < static_cast<f32>(pogue_overlay_bar_height(s_overlay))))
			return;
		// The overlay still counts the pointer as its own where the menu closed under it: it would show it again every time
		SDL_Event left{};
		left.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
		left.window.windowID = SDL_GetWindowID(s_window);
		pogue_overlay_sdl3_event(s_helper, &left);
		SDL_HideCursor();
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

// SDL's own pointer to the function in libdecor, which draws the window's frame where the desktop doesn't. Null without libdecor
extern "C" int (*WAYLAND_libdecor_dispatch)(struct libdecor*, int timeout);

namespace
{
	int (*s_libdecor_dispatch)(struct libdecor*, int) = nullptr;

	// SDL waits here for the window's first event without a time limit. When SDL's thread for the pointer has read that event already,
	// libdecor handles it and then waits for another, which doesn't come. SDL looks again each time this returns
	int dispatch_libdecor(struct libdecor* context, int timeout)
	{
		return s_libdecor_dispatch(context, timeout < 0 ? 50 : timeout);
	}

	// What the desktop knows the window by: POGUE_OVERLAY_APP_ID, the name of the game's own desktop entry, else "pogue-game".
	// Not Pogue's own, as its entry's picture would then stand for every game
	const char* app_id()
	{
		const char* given = std::getenv("POGUE_OVERLAY_APP_ID");
		const size_t length = given ? std::strlen(given) : 0;
		const auto fine = [](unsigned char c) { return std::isalnum(c) || c == '.' || c == '-' || c == '_'; };
		const bool fits = length && length <= 200 && std::all_of(given, given + length, fine);
		return fits ? given : "pogue-game";
	}

	void limit_libdecor()
	{
		if (!WAYLAND_libdecor_dispatch || WAYLAND_libdecor_dispatch == dispatch_libdecor)
			return;
		s_libdecor_dispatch = WAYLAND_libdecor_dispatch;
		WAYLAND_libdecor_dispatch = dispatch_libdecor;
	}
}

namespace window
{
	void open(const std::string& title, bool windowed, bool opengl, const std::vector<std::string>* given, WindowHandler& handler)
	{
		s_handler = &handler;
		s_opengl = opengl;
		SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
		read_parent();
		const bool background = given || s_parent;
		SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "0");
		SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, background ? "1" : "0");
		SDL_SetAppMetadata(title.empty() ? "ps3-pogue" : title.c_str(), PS3_POGUE_VERSION, app_id());
		if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
			fail("no-window", "no window can be opened: "s + SDL_GetError());
		if (const std::string_view driver = SDL_GetCurrentVideoDriver(); driver != "wayland" && driver != "x11")
			fail("no-window", "no window can be opened: neither Wayland nor X11 is there");
		limit_libdecor();
		const auto find_controllers = []
		{
			if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
				pogue_log.error("The controllers can't be read: %s", SDL_GetError());
		};
		if (!background)
			find_controllers();
		s_wake_event = SDL_RegisterEvents(1);

		PogueOverlaySettings settings;
		pogue_overlay_settings_init(&settings);
		if (!title.empty())
			settings.title = title.c_str();
		if (s_parent)
			settings.bar = false;
		s_overlay = pogue_overlay_new(&settings);

		SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (opengl ? SDL_WINDOW_OPENGL : SDL_WINDOW_VULKAN) | pogue_overlay_sdl3_window_flags(s_overlay);
		if (s_parent)
			flags |= SDL_WINDOW_HIDDEN | SDL_WINDOW_BORDERLESS;
		else if (!windowed)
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
		if (s_parent)
			enter_parent();
		if (opengl)
		{
			s_first_window = SDL_CreateWindow("ps3-pogue", 1, 1, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
			s_first_context = s_first_window ? SDL_GL_CreateContext(s_first_window) : nullptr;
			if (!s_first_context)
				fail("no-graphics", "OpenGL 4.3 doesn't work on this computer: "s + SDL_GetError());
			SDL_GL_MakeCurrent(nullptr, nullptr);
		}
		s_helper = pogue_overlay_sdl3_attach(s_overlay, s_window);
		if (given)
		{
			// (an empty list isn't none)
			std::vector<const char*> ids;
			for (const std::string& id : *given)
				ids.push_back(id.c_str());
			ids.push_back(nullptr);
			pogue_overlay_sdl3_give(s_helper, ids.data(), static_cast<int>(given->size()));
		}
		// The menu opens every controller it finds as it starts. Later ones it is told of, and takes() keeps the others' from it
		if (background)
			find_controllers();
		read_window();
		s_mouse_at = SDL_GetTicks();
		pogue_overlay_set_screenshot(s_overlay, true);
		// SDL keeps from us what isn't for this window, so RPCS3 needn't ask
		g_game_window_focused = true;
	}

	void set_title(const std::string& title)
	{
		SDL_SetWindowTitle(s_window, title.c_str());
		pogue_overlay_set_title(s_overlay, title.c_str());
	}

	void set_icon(const std::string& png)
	{
		const char* path = std::getenv("POGUE_OVERLAY_ICON");
		SDL_Surface* icon = path && *path ? SDL_LoadPNG(path) : nullptr;
		if (!icon && !png.empty())
		{
			if (SDL_Surface* own = SDL_LoadPNG_IO(SDL_IOFromConstMem(png.data(), png.size()), true))
			{
				icon = SDL_ConvertSurface(own, SDL_PIXELFORMAT_RGBA32);
				SDL_DestroySurface(own);
			}
			if (icon && icon->pitch == icon->w * 4)
				pogue_overlay_set_icon(s_overlay, icon->w, icon->h, static_cast<const uint8_t*>(icon->pixels));
		}
		if (icon)
			SDL_SetWindowIcon(s_window, icon);
		SDL_DestroySurface(icon);
	}

	u64 since_turn()
	{
		return SDL_GetTicks() - s_turned;
	}

	bool closed_while_stuck(bool menu)
	{
		constexpr u64 closing = 1000, opening = 10'000, for_menu = 2'500; // the last from when it was pressed: it may still open
		if (!s_turned || since_turn() < closing)
			return false;
		std::unique_lock events(s_events_mutex, std::try_to_lock);
		if (!events)
			return false;
		SDL_PumpEvents();
		if (SDL_HasEvent(SDL_EVENT_QUIT) || SDL_HasEvent(SDL_EVENT_WINDOW_CLOSE_REQUESTED))
			return true;
		// The last of the title bar's buttons, 46 of 32 wide
		static std::array<SDL_Event, 256> found;
		const auto look = [](u32 first, u32 last)
		{
			return std::span(found.data(), std::max(SDL_PeepEvents(found.data(), static_cast<int>(found.size()), SDL_PEEKEVENT, first, last), 0));
		};
		const f32 density = SDL_GetWindowPixelDensity(s_window), bar = static_cast<f32>(pogue_overlay_bar_height(s_overlay));
		for (const SDL_Event& event : look(SDL_EVENT_MOUSE_BUTTON_UP, SDL_EVENT_MOUSE_BUTTON_UP))
			if (event.button.button == SDL_BUTTON_LEFT && event.button.x * density >= static_cast<f32>(s_width) - bar * 46 / 32 && event.button.y * density < bar)
				return true;
		if (!menu || since_turn() < opening)
			return false;
		const auto waited = [now = SDL_GetTicksNS()](const SDL_Event& event) { return now >= event.common.timestamp + for_menu * 1'000'000; };
		for (const SDL_Event& event : look(SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_DOWN))
			if (event.key.scancode == SDL_SCANCODE_ESCAPE && (event.key.mod & SDL_KMOD_SHIFT) && waited(event) && s_handler->takes(event))
				return true;
		std::map<SDL_JoystickID, u32> held;
		for (const SDL_Event& event : look(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP))
		{
			constexpr u32 both = 1 << SDL_GAMEPAD_BUTTON_BACK | 1 << SDL_GAMEPAD_BUTTON_EAST;
			u32& buttons = held[event.gbutton.which];
			const u32 button = 1u << event.gbutton.button;
			buttons = event.gbutton.down ? buttons | button : buttons & ~button;
			if ((buttons & both) == both && waited(event) && s_handler->takes(event))
				return true;
		}
		return false;
	}

	void turn(int wait)
	{
		if (!s_window || s_in_turn)
			return;
		s_in_turn = true;
		s_turned = SDL_GetTicks();
		std::unique_lock events(s_events_mutex);
		SDL_Event event;
		// A controller's motion sensors say something hundreds of times a second. That is given on at once, and isn't a reason
		// for the rest of a turn
		for (const u64 until = s_turned + std::max(wait, 0); true;)
		{
			const u64 time = SDL_GetTicks();
			bool more = false;
			if (wait > 0 && time < until ? SDL_WaitEventTimeout(&event, static_cast<Sint32>(until - time)) : SDL_PollEvent(&event))
			{
				do
				{
					more |= event.type != SDL_EVENT_GAMEPAD_SENSOR_UPDATE;
					one_event(event);
				} while (SDL_PollEvent(&event));
				s_handler->events_done();
			}
			else
				break;
			if (more || wait <= 0 || SDL_GetTicks() >= until)
				break;
		}
		pogue_overlay_sdl3_update(s_helper);
		show_or_hide_pointer();
		events.unlock();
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

	bool hears(SDL_JoystickID which)
	{
		return pogue_overlay_sdl3_hears(s_helper, which);
	}

	PogueOverlay* overlay()
	{
		return s_overlay;
	}

	SDL_Window* sdl()
	{
		return s_window;
	}

	void x_error()
	{
		const auto display = static_cast<Display*>(SDL_GetPointerProperty(SDL_GetWindowProperties(s_window), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr));
		XWindowAttributes unused;
		if (display)
			XGetWindowAttributes(display, 0x1ffffffe, &unused);
	}

	bool in_parent()
	{
		return s_parent != 0;
	}

	int display_height()
	{
		// Of the picture in it, which keeps its shape
		if (s_parent)
			return std::min<int>(s_height, s_width * 9 / 16);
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
