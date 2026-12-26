// In place of RPCS3's system_progress.cpp and shader_loading_dialog_native.cpp, which show its own dialogs
#include "stdafx.h"
#include "views.h"

#include "Emu/IdManager.h"
#include "Emu/System.h"
#include "Emu/system_utils.hpp"
#include "Emu/RSX/Overlays/Shaders/shader_loading_dialog_native.h"
#include "Emu/RSX/Overlays/overlay_message_dialog.h"
#include "Emu/RSX/RSXThread.h"
#include "Emu/system_progress.hpp"
#include "Utilities/Thread.h"
#include "util/asm.hpp"

lf_array<atomic_ptr<std::string>> g_progr_text_queue;
progress_dialog_string_t g_progr_text{};
atomic_t<u32> g_progr_ftotal{0};
atomic_t<u32> g_progr_fdone{0};
atomic_t<u64> g_progr_ftotal_bits{0};
atomic_t<u64> g_progr_fknown_bits{0};
atomic_t<u32> g_progr_ptotal{0};
atomic_t<u32> g_progr_pdone{0};
atomic_t<bool> g_system_progress_canceled{false};
atomic_t<system_progress_stop_state> g_system_progress_stopping{system_progress_stop_state::stop_state_disabled};

namespace
{
	struct Counts
	{
		bool text;
		u32 ftotal, fdone;
		u64 ftotal_bits, fknown_bits;
		u32 ptotal, pdone;
		bool operator==(const Counts&) const = default;

		bool complete() const { return !text && ftotal == fdone && ptotal == pdone; }
	};

	// All of them as they were at one moment
	Counts read_counts()
	{
		const auto once = [] { return Counts{!!g_progr_text, g_progr_ftotal, g_progr_fdone, g_progr_ftotal_bits, g_progr_fknown_bits, g_progr_ptotal, g_progr_pdone}; };
		for (Counts last = once();;)
		{
			const Counts now = once();
			if (now == last)
				return now;
			last = now;
		}
	}

	void take_away(const Counts& c)
	{
		g_progr_fdone -= c.fdone;
		g_progr_pdone -= c.pdone;
		g_progr_ftotal_bits -= c.ftotal_bits;
		g_progr_fknown_bits -= c.fknown_bits;
		g_progr_ftotal -= c.ftotal;
		g_progr_ptotal -= c.ptotal;
		g_progr_ptotal.notify_all();
	}

	// The bar. It never goes back: when there turns out to be more to do, the way that is left is shared out anew
	struct Bar
	{
		f64 shown = 0, from = 0, to = 1000;
		u64 done_before = 0;

		void part(f64 end, u64 done)
		{
			from = shown;
			to = end;
			done_before = done;
		}

		u64 move(u64 done, u64 total)
		{
			const f64 left = total > done_before ? static_cast<f64>(total - done_before) : 1;
			const f64 next = from + (to - from) * std::min((done - std::min(done, done_before)) / left, 1.);
			if (next < shown)
				part(to, done);
			else // More is often found right after the last of what was known: the rest of the way isn't gone at once
				shown += std::min(next - shown, (to - shown) / 32);
			return static_cast<u64>(shown);
		}
	};

	// The console's own programs are translated first, and until then the game's aren't counted
	bool game_has_started()
	{
		if (Emu.GetTitleID().empty())
			return false; // not known yet
		// Its folder is made early, but the first of it is only there once its turn has come
		const std::string folder = rpcs3::utils::get_cache_dir() + Emu.GetTitleID() + "/";
		for (auto&& entry : fs::dir(folder))
			if (entry.is_directory && entry.name.starts_with("ppu-"))
				for (auto&& file : fs::dir(folder + entry.name))
					if (file.name.find(".obj") != umax)
						return true;
		return false;
	}

	bool ending()
	{
		return g_system_progress_stopping || thread_ctrl::state() == thread_state::aborting;
	}
}

void progress_dialog_server::operator()()
{
	g_system_progress_stopping = system_progress_stop_state::stop_state_disabled;
	g_system_progress_canceled = false;

	while (!ending())
	{
		Counts now = read_counts();
		if (!now.text)
		{
			if ((now.ftotal || now.ptotal) && now.complete())
				take_away(now);
			thread_ctrl::wait_for(20'000);
			continue;
		}

		g_system_progress_canceled = false;
		if (const auto renderer = rsx::get_current_renderer())
			renderer->is_initialized.wait(0, atomic_wait_timeout(5 * 1000000000ull));
		const bool in_game = g_fxo->get<progress_dialog_workaround>().show_overlay_message_only;
		const u64 start = get_system_time();
		Bar bar;
		bool own = in_game || game_has_started();
		if (!own)
			bar.to = 300;

		while (!ending())
		{
			now = read_counts();
			if (now.complete())
				break;
			// Some programs may not be found yet: guess how many parts there will be from the files known so far
			const bool bits = now.fknown_bits && now.ftotal_bits;
			const u64 known = std::max<u64>(bits ? now.fknown_bits : now.ftotal, 1);
			const u64 total = utils::rational_mul<u64>(std::max<u64>(now.ptotal, 1), std::max<u64>(bits ? now.ftotal_bits : now.ftotal, 1), known);
			if (!own && game_has_started())
			{
				own = true;
				bar.part(1000, now.pdone);
			}
			const u64 done = bar.move(now.pdone, total);
			// In the game it's only worth a word if it takes long
			if (!in_game || (now.pdone < now.ptotal && get_system_time() - start > 500'000))
				show_loading("programs", done, 1000, in_game);
			thread_ctrl::wait_for(50'000);
		}
		hide_loading();
		if (!ending())
			take_away(now);
	}

	if (g_progr_ptotal.exchange(0))
		g_progr_ptotal.notify_all();
}

progress_dialog_server::~progress_dialog_server()
{
	g_progr_ftotal.release(0);
	g_progr_fdone.release(0);
	g_progr_ftotal_bits.release(0);
	g_progr_fknown_bits.release(0);
	g_progr_ptotal.release(0);
	g_progr_pdone.release(0);
	g_progr_text.data.release(std::common_type_t<progress_dialog_string_t::data_t>{});
}

namespace rsx
{
	// RPCS3 loads the shaders it kept in two steps, with a bar each: ours goes on from the first to the second
	static std::array<u32, 2> s_done{}, s_limit{};

	static void show_shaders(rsx::thread* owner)
	{
		const auto part = [](int i) { return u64{500} * std::min(s_done[i], s_limit[i]) / std::max<u32>(s_limit[i], 1); };
		show_loading("shaders", part(0) + part(1), 1000, false);
		if (owner)
			owner->flip({});
	}

	shader_loading_dialog_native::shader_loading_dialog_native(rsx::thread* ptr)
		: owner(ptr)
	{
	}

	void shader_loading_dialog_native::create(const std::string&, const std::string&)
	{
		s_done = {};
		s_limit = {};
		show_loading("shaders", 0, 1000, false);
	}

	void shader_loading_dialog_native::update_msg(u32, std::string)
	{
	}

	void shader_loading_dialog_native::inc_value(u32 index, u32 value)
	{
		if (index < s_done.size())
			s_done[index] += value;
		show_shaders(owner);
	}

	void shader_loading_dialog_native::set_value(u32 index, u32 value)
	{
		if (index < s_done.size())
			s_done[index] = value;
		show_shaders(owner);
	}

	void shader_loading_dialog_native::set_limit(u32 index, u32 limit)
	{
		if (index < s_limit.size())
			s_limit[index] = limit;
		show_shaders(owner);
	}

	void shader_loading_dialog_native::refresh()
	{
		show_shaders(owner);
	}

	void shader_loading_dialog_native::close()
	{
		hide_loading();
	}

	void shader_loading_dialog_native::enable_hold_to_skip()
	{
	}
}
