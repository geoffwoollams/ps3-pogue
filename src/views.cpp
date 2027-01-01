#include "stdafx.h"
#include "views.h"
#include "common.h"

#include "Emu/IdManager.h"
#include "Emu/RSX/Overlays/overlay_manager.h"
#include "Emu/RSX/Overlays/overlays.h"
#include "Emu/System.h"

#include <mutex>

using namespace rsx::overlays;

namespace
{
	struct Picture : image_info_base
	{
		std::vector<u8> bytes; // red, green, blue, alpha
		const u8* get_data() const override { return bytes.data(); }
	};

	struct Layer
	{
		bool shown = false;
		s32 x = 0, y = 0, width = 0, height = 0;
		f32 opacity = 1;
		s32 pixel_width = 0, pixel_height = 0;
		std::vector<u8> bytes;
		u32 generation = umax;
		u64 change = 0; // counts the pictures
	};

	// The main thread writes it, RPCS3's drawing thread reads it
	std::mutex s_layers_mutex;
	std::array<Layer, POGUE_OVERLAY_LAYER_COUNT> s_layers;
	bool s_changed = false;

	class MenuView final : public overlay
	{
	public:
		MenuView()
		{
			use_window_space = true;
			visible = true;
		}

		void set_render_viewport(u16 width, u16 height) override
		{
			m_width = std::max<u16>(width, 1);
			m_height = std::max<u16>(height, 1);
		}
		u16 get_virtual_width() const override { return m_width; }
		u16 get_virtual_height() const override { return m_height; }

		compiled_resource get_compiled() override
		{
			// The renderer knows a picture by its address, so an old one stays until the renderer has let go of it
			m_old.clear();
			compiled_resource result;
			std::lock_guard lock(s_layers_mutex);
			for (usz i = 0; i < s_layers.size(); i++)
			{
				const Layer& layer = s_layers[i];
				if (!layer.shown || layer.bytes.empty())
					continue;
				Mine& mine = m_mine[i];
				if (!mine.picture || mine.picture->w != layer.pixel_width || mine.picture->h != layer.pixel_height)
				{
					if (mine.picture)
					{
						m_old.push_back(std::move(mine.picture));
						status_flags |= status_bits::invalidate_image_cache;
					}
					mine.picture = std::make_unique<Picture>();
					mine.picture->w = layer.pixel_width;
					mine.picture->h = layer.pixel_height;
					mine.picture->channels = 4;
					mine.change = umax;
				}
				if (mine.change != layer.change)
				{
					mine.picture->bytes = layer.bytes;
					mine.picture->dirty = true;
					mine.change = layer.change;
				}
				image_view view;
				view.set_pos(static_cast<s16>(layer.x), static_cast<s16>(layer.y));
				view.set_size(static_cast<u16>(layer.width), static_cast<u16>(layer.height));
				view.back_color.a = 0;
				view.fore_color.a = layer.opacity;
				view.set_raw_image(mine.picture.get());
				result.add(view.get_compiled());
			}
			return result;
		}

	private:
		struct Mine
		{
			std::unique_ptr<Picture> picture;
			u64 change = umax;
		};
		std::array<Mine, POGUE_OVERLAY_LAYER_COUNT> m_mine;
		std::vector<std::unique_ptr<Picture>> m_old;
		u16 m_width = virtual_width, m_height = virtual_height;
	};

	// ---- while the game is made ready

	std::mutex s_loading_mutex;
	LoadingText s_text;
	struct
	{
		bool shown = false, small = false;
		u32 permille = 0;
	} s_loading;

	class LoadingView final : public overlay
	{
	public:
		LoadingView()
		{
			std::lock_guard lock(s_loading_mutex);
			m_background.set_size(virtual_width, virtual_height);
			m_background.back_color = color4f(0.055f, 0.063f, 0.075f, 1.f);
			m_title.set_pos(140, 262);
			m_title.set_size(1000, 48);
			m_title.set_font(24);
			m_title.align_text(overlay_element::center);
			m_title.set_text(s_text.title);
			m_title.back_color.a = 0;
			m_wait.set_pos(140, 392);
			m_wait.set_size(1000, 80);
			m_wait.set_font(14);
			m_wait.set_wrap_text(true);
			m_wait.align_text(overlay_element::center);
			m_wait.set_text(s_text.wait);
			m_wait.back_color.a = 0;
			m_wait.fore_color = color4f(0.72f, 0.75f, 0.79f, 1.f);
			m_groove.back_color = color4f(0.35f, 0.37f, 0.41f, 1.f);
			m_bar.back_color = color4f(1.f, 1.f, 1.f, 1.f);
			visible = true;
		}

		compiled_resource get_compiled() override
		{
			bool small;
			f32 part;
			{
				std::lock_guard lock(s_loading_mutex);
				small = s_loading.small;
				part = s_loading.permille / 1000.f;
			}
			const s16 left = small ? 480 : 390, top = small ? 690 : 346;
			const u16 width = virtual_width - 2 * left, height = small ? 4 : 6;
			m_groove.set_pos(left, top);
			m_groove.set_size(width, height);
			m_bar.set_pos(left, top);
			m_bar.set_size(std::max<u16>(static_cast<u16>(width * part), 1), height);
			compiled_resource result;
			if (!small)
			{
				result.add(m_background.get_compiled());
				result.add(m_title.get_compiled());
				result.add(m_wait.get_compiled());
			}
			m_groove.refresh();
			m_bar.refresh();
			result.add(m_groove.get_compiled());
			result.add(m_bar.get_compiled());
			return result;
		}

	private:
		overlay_element m_background, m_groove, m_bar;
		label m_title, m_wait;
	};
}

void show_layers(const PogueOverlayLayer* layers, int count)
{
	// Only this thread writes the layers, so it may read them without the lock. The colours are worked out before the lock is
	// taken: the thread that draws the game waits for nothing but the copy
	static std::vector<u8> colours;
	std::array<bool, POGUE_OVERLAY_LAYER_COUNT> shown{};
	for (int i = 0; i < count; i++)
	{
		const PogueOverlayLayer& from = layers[i];
		if (from.id < 0 || from.id >= POGUE_OVERLAY_LAYER_COUNT || from.width <= 0 || from.height <= 0)
			continue;
		Layer& to = s_layers[from.id];
		shown[from.id] = true;
		const bool moved = !to.shown || to.x != from.x || to.y != from.y || to.width != from.width || to.height != from.height || to.opacity != from.opacity;
		const bool fresh = to.generation != from.generation || to.pixel_width != from.pixel_width || to.pixel_height != from.pixel_height;

		s32 left = from.changed_x, top = from.changed_y, right = left + from.changed_width, bottom = top + from.changed_height;
		if (fresh)
		{
			left = top = 0;
			right = from.pixel_width;
			bottom = from.pixel_height;
		}
		const bool drawn = left < right && top < bottom;
		const usz row = drawn ? usz{4} * (right - left) : 0;
		if (drawn)
		{
			// RPCS3 blends colours that aren't multiplied by their opacity yet
			colours.resize(row * (bottom - top));
			u8* out = colours.data();
			for (s32 y = top; y < bottom; y++)
			{
				const u32* in = from.pixels + usz{0} + s64{y} * from.pixel_width + left;
				for (s32 x = left; x < right; x++, in++, out += 4)
				{
					const u32 a = *in >> 24;
					const auto part = [&](int shift) { return static_cast<u8>(a ? std::min<u32>(((*in >> shift & 255) * 255 + a / 2) / a, 255) : 0); };
					out[0] = part(16);
					out[1] = part(8);
					out[2] = part(0);
					out[3] = static_cast<u8>(a);
				}
			}
		}

		std::lock_guard lock(s_layers_mutex);
		s_changed |= moved || drawn;
		to.x = from.x;
		to.y = from.y;
		to.width = from.width;
		to.height = from.height;
		to.opacity = from.opacity;
		if (fresh)
		{
			to.generation = from.generation;
			to.pixel_width = from.pixel_width;
			to.pixel_height = from.pixel_height;
			to.bytes.resize(usz{4} * from.pixel_width * from.pixel_height);
		}
		if (!drawn)
			continue;
		for (s32 y = top; y < bottom; y++)
			std::memcpy(to.bytes.data() + (s64{y} * from.pixel_width + left) * 4, colours.data() + row * (y - top), row);
		to.change++;
	}
	std::lock_guard lock(s_layers_mutex);
	for (usz i = 0; i < shown.size(); i++)
	{
		s_changed |= s_layers[i].shown != shown[i];
		s_layers[i].shown = shown[i];
	}
}

void refresh_layers()
{
	bool any = false;
	{
		std::lock_guard lock(s_layers_mutex);
		for (const Layer& layer : s_layers)
			any |= layer.shown;
		if (!any && !s_changed)
			return;
	}
	if (Emu.IsStopped() || Emu.IsReady())
		return;
	const auto manager = g_fxo->try_get<display_manager>();
	if (!manager)
		return;

	std::shared_ptr<MenuView> mine = manager->get<MenuView>();
	bool last = false;
	if (mine)
	{
		manager->lock_shared();
		const auto& views = manager->get_views();
		last = !views.empty() && views.back() == mine;
		manager->unlock_shared();
	}
	bool changed;
	{
		std::lock_guard lock(s_layers_mutex);
		changed = std::exchange(s_changed, false);
	}
	if (!any)
	{
		if (mine)
			manager->remove(mine->uid);
		changed = true;
	}
	else if (!last)
	{
		if (mine)
			manager->remove(mine->uid);
		auto fresh = std::make_shared<MenuView>();
		mine = manager->add(fresh, false);
		changed = true;
	}
	if (changed && mine)
		mine->refresh();
}

void set_loading_text(LoadingText text)
{
	std::lock_guard lock(s_loading_mutex);
	s_text = std::move(text);
}

void show_loading(const char* step, u64 done, u64 total, bool small)
{
	const u32 permille = static_cast<u32>(std::min<u64>(done, total) * 1000 / std::max<u64>(total, 1));
	bool lines, fresh;
	static u32 told = umax;
	{
		std::lock_guard lock(s_loading_mutex);
		fresh = !s_loading.shown || s_loading.small != small;
		s_loading.shown = true;
		s_loading.small = small;
		s_loading.permille = permille;
		lines = s_text.lines && !small && (fresh || told != permille / 10);
		told = permille / 10;
	}
	if (lines)
		say(fmt::format("{\"progress\": {\"step\": \"%s\", \"done\": %d, \"total\": %d}}\n", step, std::min(done, total), total));
	if (const auto manager = g_fxo->try_get<display_manager>())
	{
		auto view = manager->get<LoadingView>();
		if (!view || fresh)
			view = manager->create<LoadingView>();
		view->refresh();
	}
}

void hide_loading()
{
	bool lines;
	{
		std::lock_guard lock(s_loading_mutex);
		if (!s_loading.shown)
			return;
		s_loading.shown = false;
		lines = s_text.lines && !s_loading.small;
	}
	if (lines)
		say("{\"progress\": null}\n");
	if (const auto manager = g_fxo->try_get<display_manager>())
	{
		if (const auto view = manager->get<LoadingView>())
		{
			manager->remove(view->uid);
			view->refresh();
		}
	}
}

bool is_loading()
{
	std::lock_guard lock(s_loading_mutex);
	return s_loading.shown && !s_loading.small;
}
