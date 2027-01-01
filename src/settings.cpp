#include "stdafx.h"
#include "settings.h"
#include "names.h"

#include "Emu/system_config.h"
#include "Emu/RSX/VK/vkutils/instance.h"
#include "Utilities/Thread.h"
#include "Utilities/StrUtil.h"

#include <condition_variable>
#include <mutex>

LOG_CHANNEL(pogue_log, "POGUE");

namespace
{
	struct Choice
	{
		const char* value;
		const char* core; // what RPCS3 calls it; null: worked out below
	};

	struct Setting
	{
		const char* name;
		const char* core; // RPCS3's setting; null: worked out below
		const char* about;
		std::vector<Choice> choices{}; // the first is the default
		int least = 0, most = 0;       // or a number, or any text
	};

	const std::vector<Setting>& all_settings()
	{
		static const std::vector<Setting> list = {
			{"resolution", nullptr, "Times the console's own resolution the picture is drawn at; auto fits the display and the graphics card",
				{{"auto", nullptr}, {"1", "100"}, {"1.5", "150"}, {"2", "200"}, {"3", "300"}, {"4", "400"}}},
			{"picture_shape", "Video/Stretch To Display Area", "stretch: the picture fills the window, whatever its shape",
				{{"game", "false"}, {"stretch", "true"}}},
			{"screen", "Video/Output Scaling Mode", "How the picture is fitted to the window; sharp is AMD's FidelityFX",
				{{"smooth", "Bilinear"}, {"sharp", "FidelityFX Super Resolution"}, {"pixels", "Nearest"}}},
			{"smooth_edges", "Video/MSAA", "off: rougher edges, and faster on a slow graphics card",
				{{"on", "Auto"}, {"off", "Disabled"}}},
			{"anisotropic_filter", "Video/Anisotropic Filter Override", "Sharper floors and roads; auto: as the game has it",
				{{"auto", "0"}, {"2", "2"}, {"4", "4"}, {"8", "8"}, {"16", "16"}}},
			{"frame_limit", "Video/Frame limit", "Pictures a second at the most; auto: as the game has it",
				{{"auto", "Auto"}, {"30", "30"}, {"60", "60"}, {"off", "Off"}}},
			{"frame_skip", "Video/Enable Frame Skip", "on: leaves pictures out when the graphics card is too slow",
				{{"off", "false"}, {"on", "true"}}},
			{"vsync", "Video/VSync Mode", "on: no torn pictures on X11, a little later",
				{{"off", "Disabled"}, {"on", "Full"}}},
			{"shaders", "Video/Shader Mode", "What happens the first time something is drawn: background leaves it out for a moment, wait stops the game for a "
				"moment, interpreter draws it slowly at first and takes much longer to start",
				{{"background", "Async Recompiler (multi-threaded)"}, {"interpreter", "Async Recompiler with Shader Interpreter"}, {"wait", "Legacy Recompiler (single-threaded)"}}},
			{"processor", "Core/SPU Block Size", "fast and fastest speed up some games on a slow processor, and break others",
				{{"safe", "Safe"}, {"fast", "Mega"}, {"fastest", "Giga"}}},
			{"language", "System/Language", "The console's language, for games that have several; auto: the desktop's",
				{{"auto", nullptr}, {"en", "English (US)"}, {"en-GB", "English (UK)"}, {"ja", "Japanese"}, {"fr", "French"}, {"es", "Spanish"}, {"de", "German"},
				{"it", "Italian"}, {"nl", "Dutch"}, {"pt", "Portuguese (Portugal)"}, {"pt-BR", "Portuguese (Brazil)"}, {"ru", "Russian"}, {"ko", "Korean"},
				{"zh-TW", "Chinese (Traditional)"}, {"zh", "Chinese (Simplified)"}, {"fi", "Finnish"}, {"sv", "Swedish"}, {"da", "Danish"}, {"no", "Norwegian"},
				{"pl", "Polish"}, {"tr", "Turkish"}}},
			{"confirm_button", "System/Enter button assignment", "circle: as on Japanese consoles",
				{{"cross", "Enter with cross"}, {"circle", "Enter with circle"}}},
			{"sound", "Audio/Audio Format", "What the game is told is connected",
				{{"stereo", "Stereo"}, {"surround", "Surround 5.1"}, {"surround7", "Surround 7.1"}}},
			{"lan_play", nullptr, "Playing with others over a local network or a VPN, in games with a LAN mode; off: the game sees no network, unless it may use the internet",
				{{"on", nullptr}, {"off", nullptr}}},
			{"internet", nullptr, "Games can use the internet: names, and their own servers, where there are still some. Never the console maker's online service",
				{{"off", nullptr}, {"on", nullptr}}},
			{"lan_peers", nullptr, "Where to look for others who aren't found by themselves: addresses or names, separated by commas, each with :PORT if it isn't the usual one"},
			{"player_name", nullptr, "What games call the player: up to 15 letters A to Z, digits and single spaces, a letter first; empty: a name from a list, always the same one"},
			{"volume", nullptr, "0 to 100; as it was last time without it", {}, 0, 100},
			{"rumble", nullptr, "Vibration", {{"on", nullptr}, {"off", nullptr}}},
			{"motion", nullptr, "The controller's motion sensors, if it has any", {{"on", nullptr}, {"off", nullptr}}},
			{"only_players", nullptr, "on: as --only-players, nothing but the devices --player names is used, whether the window is in front or not",
				{{"off", nullptr}, {"on", nullptr}}},
			{"show_fps", "Video/Performance Overlay/Enabled", "Pictures a second in the corner",
				{{"off", "false"}, {"on", "true"}}},
			{"graphics_card", nullptr, "Which, where there are two: auto and fast take the faster",
				{{"auto", nullptr}, {"fast", nullptr}, {"saving", nullptr}}},
			{"renderer", "Video/Renderer", "auto: Vulkan if it works, or else OpenGL",
				{{"auto", nullptr}, {"vulkan", "Vulkan"}, {"opengl", "OpenGL"}}},
		};
		return list;
	}

	cfg::_base* find(cfg::node& root, std::string_view path)
	{
		cfg::node* node = &root;
		while (true)
		{
			const usz slash = path.find('/');
			const std::string_view name = path.substr(0, slash);
			cfg::_base* found = nullptr;
			for (cfg::_base* child : node->get_nodes())
			{
				// A name of RPCS3's may have a slash in it
				if (child->get_name() == path && child->get_type() != cfg::type::node)
					return child;
				if (child->get_name() == name && child->get_type() == cfg::type::node)
					found = child;
			}
			if (!found || slash == umax)
				return nullptr;
			node = static_cast<cfg::node*>(found);
			path.remove_prefix(slash + 1);
		}
	}

	bool put(cfg::node& root, std::string_view path, const std::string& value)
	{
		cfg::_base* entry = find(root, path);
		return entry && entry->from_string(value);
	}

	std::string choices(const Setting& s)
	{
		std::string text;
		for (const Choice& c : s.choices)
			text += (text.empty() ? "" : ", ") + std::string(c.value);
		return text.empty() ? fmt::format("%d to %d", s.least, s.most) : text;
	}

	std::string desktop_language()
	{
		std::string wanted;
		for (const char* name : {"LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"})
		{
			if (const char* value = std::getenv(name); value && *value)
			{
				wanted = std::string(value).substr(0, std::string_view(value).find_first_of(":.@"));
				break;
			}
		}
		std::replace(wanted.begin(), wanted.end(), '_', '-');
		if (wanted == "nb" || wanted.starts_with("nb-") || wanted.starts_with("nn"))
			wanted = "no";
		if (wanted == "zh-HK" || wanted == "zh-MO" || wanted.starts_with("zh-Hant"))
			wanted = "zh-TW";
		if (wanted.starts_with("en-") && wanted != "en-US")
			wanted = "en-GB";
		for (const std::string& name : {wanted, wanted.substr(0, wanted.find('-'))})
			for (const Setting& s : all_settings())
				if (s.name == "language"sv)
					for (const Choice& c : s.choices)
						if (c.core && name == c.value)
							return c.core;
		return "English (US)";
	}

	void list_core(const cfg::node& node, const std::string& path, std::string& json)
	{
		for (const cfg::_base* child : node.get_nodes())
		{
			const std::string name = path + child->get_name();
			if (child->get_type() == cfg::type::node)
			{
				list_core(static_cast<const cfg::node&>(*child), name + "/", json);
				continue;
			}
			std::string values;
			for (const std::string& value : child->to_list())
				values += (values.empty() ? "" : ", ") + in_quotes(value);
			json += ",\n  {\"name\": " + in_quotes("core." + name) + ", \"default\": " + in_quotes(child->to_string()) + (values.empty() ? "" : ", \"values\": [" + values + "]") + "}";
		}
	}
}

std::string setting(const Options& options, std::string_view name)
{
	if (const auto found = options.settings.find(std::string(name)); found != options.settings.end())
		return found->second;
	for (const Setting& s : all_settings())
		if (s.name == name && !s.choices.empty())
			return s.choices[0].value;
	return {};
}

int command_settings(bool all)
{
	std::string json;
	for (const Setting& s : all_settings())
	{
		json += (json.empty() ? "[\n  {\"name\": " : ",\n  {\"name\": ") + in_quotes(s.name);
		if (s.choices.empty() && !s.most)
		{
			json += ", \"default\": \"\"";
		}
		else if (s.choices.empty())
		{
			json += fmt::format(", \"default\": null, \"min\": %d, \"max\": %d", s.least, s.most);
		}
		else
		{
			json += ", \"default\": " + in_quotes(s.choices[0].value) + ", \"values\": [";
			for (usz i = 0; i < s.choices.size(); i++)
				json += (i ? ", " : "") + in_quotes(s.choices[i].value);
			json += "]";
		}
		json += ", \"about\": " + in_quotes(s.about) + "}";
	}
	if (all)
	{
		const auto config = std::make_unique<cfg_root>();
		list_core(*config, "", json);
	}
	say(json + "\n]\n");
	return 0;
}

std::vector<Card> graphics_cards()
{
	// A driver can hang while it looks for cards, and then Vulkan isn't for this start
	struct Shared
	{
		std::mutex mutex;
		std::condition_variable done;
		bool finished = false;
		std::vector<Card> cards;
	};
	const auto shared = std::make_shared<Shared>();
	std::thread([shared]
	{
		std::vector<Card> cards;
		{
			vk::instance instance;
			if (instance.create("ps3-pogue", true))
			{
				instance.bind();
				for (const auto& gpu : instance.enumerate_devices())
				{
					VkPhysicalDeviceProperties properties{};
					vkGetPhysicalDeviceProperties(gpu, &properties);
					VkPhysicalDeviceMemoryProperties memory{};
					vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
					if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
						continue;
					Card card{gpu.get_name(), properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU};
					for (u32 i = 0; i < memory.memoryHeapCount; i++)
						if (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
							card.memory = std::max<u64>(card.memory, memory.memoryHeaps[i].size);
					cards.push_back(std::move(card));
				}
			}
		}
		std::lock_guard lock(shared->mutex);
		shared->cards = std::move(cards);
		shared->finished = true;
		shared->done.notify_all();
	}).detach();

	std::unique_lock lock(shared->mutex);
	if (!shared->done.wait_for(lock, std::chrono::seconds(10), [&] { return shared->finished; }))
	{
		pogue_log.error("Vulkan doesn't answer");
		return {};
	}
	std::vector<Card> cards = shared->cards;
	std::stable_sort(cards.begin(), cards.end(), [](const Card& a, const Card& b) { return a.discrete > b.discrete; });
	return cards;
}

std::string core_settings(const Options& options, const std::vector<Card>& cards, int display_height)
{
	const auto config = std::make_unique<cfg_root>();

	// The parts of RPCS3 that would show something of its own, or talk to a server
	put(*config, "Miscellaneous/Exit RPCS3 when process finishes", "true");
	put(*config, "Miscellaneous/Show trophy popups", "true");
	put(*config, "Miscellaneous/Show shader compilation hint", "false");
	put(*config, "Miscellaneous/Show PPU compilation hint", "false");
	put(*config, "Miscellaneous/Show autosave/autoload hint", "false");
	put(*config, "Miscellaneous/Show capture hints", "false");
	put(*config, "Miscellaneous/Show pressure intensity toggle hint", "false");
	put(*config, "Miscellaneous/Show analog limiter toggle hint", "false");
	put(*config, "Miscellaneous/Show mouse and keyboard toggle hint", "false");
	put(*config, "Miscellaneous/Pause emulation on RPCS3 focus loss", "false");
	put(*config, "Input/Output/Mouse", "Null");
	put(*config, "Audio/Music Handler", "Null");
	put(*config, "Video/Record With Overlays", "false");
	put(*config, "Video/Performance Overlay/Detail level", "Minimal");

	// Our defaults come first, then RPCS3's advice for this game, then what was asked for
	for (const bool asked : {false, true})
	{
		if (asked && !options.recommended.empty() && !config->from_string(options.recommended))
			fail("bad-setting", "the recommended settings can't be read");

		for (const Setting& s : all_settings())
		{
			const auto wanted = options.settings.find(s.name);
			if (asked != (wanted != options.settings.end()) || s.choices.empty())
				continue;
			const std::string value = asked ? wanted->second : s.choices[0].value;
			const auto choice = std::find_if(s.choices.begin(), s.choices.end(), [&](const Choice& c) { return c.value == value; });
			if (choice == s.choices.end())
				fail("bad-setting", s.name + " can be "s + choices(s) + ", not " + value);
			if (s.core && choice->core && !put(*config, s.core, choice->core))
				fail("bad-setting", s.name + "="s + value + " isn't known to RPCS3");
		}
	}
	for (const auto& [name, value] : options.settings)
	{
		const auto known = std::find_if(all_settings().begin(), all_settings().end(), [&](const Setting& s) { return s.name == name; });
		if (known == all_settings().end())
			fail("bad-setting", "there is no setting " + name);
		if (name == "player_name")
		{
			if (!value.empty() && !names_valid(value.c_str()))
				fail("bad-setting", name + " can be up to 15 letters A to Z, digits and single spaces, a letter first, not " + value);
		}
		else if (known->choices.empty() && !known->most)
		{
			if (value.size() > 1000 || std::any_of(value.begin(), value.end(), [](u8 c) { return !std::isalnum(c) && !std::strchr(".-_:, ", c); }))
				fail("bad-setting", name + " can be addresses or names, separated by commas, not " + value);
		}
		else if (known->choices.empty())
		{
			s64 number = 0;
			if (!try_to_int64(&number, value, known->least, known->most))
				fail("bad-setting", name + " can be " + choices(*known) + ", not " + value);
		}
	}

	if (setting(options, "language") == "auto")
		put(*config, "System/Language", desktop_language());

	const Card* card = cards.empty() ? nullptr : setting(options, "graphics_card") == "saving" ? &cards.back() : &cards.front();
	const std::string renderer = setting(options, "renderer");
	if (renderer == "vulkan" && !card)
		fail("no-graphics", "Vulkan doesn't work on this computer");
	put(*config, "Video/Renderer", renderer == "opengl" || !card ? "OpenGL" : "Vulkan");
	if (card)
		put(*config, "Video/Vulkan/Adapter", card->name);

	const std::string resolution = setting(options, "resolution");
	if (resolution == "auto")
	{
		// The console draws 720 lines, as a rule. More only on a graphics card with 12 GB, which has power to spare (and says a little less)
		int percent = 100;
		if (card && card->discrete && card->memory >= 23ull << 29)
			percent = display_height >= 1400 ? 200 : display_height >= 1000 ? 150 : 100;
		if (options.recommended.find("Resolution Scale") == umax)
			put(*config, "Video/Resolution Scale", std::to_string(percent));
	}
	else
	{
		for (const Setting& s : all_settings())
			if (s.name == "resolution"sv)
				for (const Choice& c : s.choices)
					if (resolution == c.value)
						put(*config, "Video/Resolution Scale", c.core);
	}

	for (const auto& [name, value] : options.core)
	{
		cfg::_base* entry = find(*config, name);
		if (!entry)
			fail("bad-setting", "RPCS3 has no setting " + name);
		if (!entry->from_string(value))
		{
			std::string list;
			for (const std::string& v : entry->to_list())
				list += (list.empty() ? ": it can be " : ", ") + v;
			fail("bad-setting", "core." + name + " can't be " + value + list);
		}
	}

	// Whatever was asked for: no door into the console for anyone on this computer, and no way out of its folders for the game
	put(*config, "Miscellaneous/GDB Server", "");
	put(*config, "VFS/Enable /host_root/", "false");

	// Only what lan.cpp lets through, whatever was asked for
	put(*config, "Net/Internet enabled", setting(options, "lan_play") == "on" || setting(options, "internet") == "on" ? "Connected" : "Disconnected");
	put(*config, "Net/PSN status", "Disconnected");
	put(*config, "Net/UPNP Enabled", "false");
	put(*config, "Net/IP swap list", "");
	put(*config, "Net/Bind address", "0.0.0.0");
	return config->to_string();
}
