// RPCS3's game patches: which there are for a game, and turning on the ones that were asked for. The list is a file in the
// data folder's patches/, which Pogue puts there. It doesn't say what a patch is for: that is guessed
// from its name, for sorting them, and none is on by itself.
#include "stdafx.h"
#include "patches.h"

#include "Utilities/bin_patch.h"
#include "Utilities/version.h"

#include <charconv>
#include <cmath>
#include <set>
#include <tuple>

namespace
{
	using Info = patch_engine::patch_info;
	using Value = patch_engine::patch_config_value;

	constexpr u64 most_bytes = 64 * 1024 * 1024;

	std::string list_file()
	{
		return data_folder() + "/patches/patch.yml";
	}

	bool is_whole(const Value& value)
	{
		return value.type == patch_configurable_type::long_range || value.type == patch_configurable_type::long_enum;
	}

	bool is_choice(const Value& value)
	{
		return value.type == patch_configurable_type::double_enum || value.type == patch_configurable_type::long_enum;
	}

	std::string number(f64 value)
	{
		char text[64];
		if (!std::isfinite(value))
			return "null";
		return {text, std::to_chars(text, text + sizeof(text), value).ptr};
	}

	// Which entry of a patch counts for this game and version: RPCS3 looks for the version first, then for "All"
	std::string matching(const patch_engine::patch_app_versions& versions, const std::string& version)
	{
		return versions.contains(version) ? version : versions.contains(patch_key::all) ? patch_key::all : std::string{};
	}

	enum class Fit
	{
		yes,           // made for this game and version
		other_program, // the same, but the program isn't the one it is for
		other_version, // for this game, but not as it is here
		every_game,    // the list has it for all games: it only does something in some
	};

	// What the player sees as one patch may be several: one for each program of the game, told apart by a hash of it
	struct Entry
	{
		std::vector<Info*> parts;
		std::string matched;
	};

	// By name and, for other versions, by version too
	using Entries = std::map<std::tuple<Fit, std::string, std::string>, Entry>;

	Entries patches_for(patch_engine::patch_map& list, const std::string& id, const std::string& version)
	{
		std::map<std::string, patch_engine::patch_container*> sorted;
		for (auto& [hash, container] : list)
			sorted.emplace(hash, &container);
		Entries found;
		for (auto& [hash, container] : sorted)
		{
			for (auto& [name, info] : container->patch_info_map)
			{
				Info* const part = &info;
				if (part->data_list.empty())
					continue;
				const auto add = [&](Fit fit, const std::string& other, const std::string& matched)
				{
					Entry& entry = found[{fit, other, part->description}];
					if (entry.parts.empty() || entry.parts.back() != part)
						entry.parts.push_back(part);
					if (entry.matched.empty() || entry.matched == patch_key::all)
						entry.matched = matched;
				};
				for (const auto& [title, serials] : part->titles)
				{
					if (const auto serial = serials.find(id); serial != serials.end())
					{
						if (const std::string matched = matching(serial->second, version); !matched.empty())
							add(Fit::yes, {}, matched);
						else
							for (const auto& [other, state] : serial->second)
								add(Fit::other_version, other, other);
					}
					else if (const auto every = serials.find(patch_key::all); every != serials.end())
					{
						if (const std::string matched = matching(every->second, version); !matched.empty())
							add(Fit::every_game, {}, matched);
					}
				}
			}
		}
		return found;
	}

	void turn_on(Info& patch, const std::string& id, const std::string& version, const std::map<std::string, Value>& values)
	{
		for (auto& [title, serials] : patch.titles)
		{
			auto serial = serials.find(id);
			if (serial == serials.end())
				serial = serials.find(patch_key::all);
			if (serial == serials.end())
				continue;
			if (const auto entry = serial->second.find(matching(serial->second, version)); entry != serial->second.end())
			{
				entry->second.enabled = true;
				entry->second.config_values = values;
			}
		}
	}

	std::string values_json(const Entry& entry)
	{
		std::map<std::string, const Value*> values;
		for (const Info* part : entry.parts)
			for (const auto& [name, value] : part->default_config_values)
				values.emplace(name, &value);
		std::string json;
		for (const auto& [name, value] : values)
		{
			json += (json.empty() ? "" : ", ") + ("{\"name\": " + in_quotes(name)) + ", \"default\": " + number(value->value) + ", \"whole\": " + (is_whole(*value) ? "true" : "false");
			if (is_choice(*value))
			{
				json += ", \"choices\": [";
				for (usz i = 0; i < value->allowed_values.size(); i++)
					json += (i ? ", " : "") + ("{\"name\": " + in_quotes(value->allowed_values[i].label)) + ", \"value\": " + number(value->allowed_values[i].value) + "}";
				json += "]";
			}
			else
			{
				json += ", \"min\": " + number(value->min) + ", \"max\": " + number(value->max);
			}
			json += "}";
		}
		return json;
	}

	// What a patch is for, by its name: the first that has one of its words
	const char* kind_of(std::string name)
	{
		std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
		name = " " + name + " ";
		static constexpr std::pair<const char*, std::string_view> words[] = {
			{"cheat", "cheat"},
			{"frame rate", "fps|framerate|frame rate|delta time|deltatime|timestep|logic rate|speedboost"},
			{"widescreen", "aspect ratio|widescreen|ultrawide|21:9|32:9|16:9|16:10|wide patch"},
			{"other", "debug|script printing|mod loader|mod support| dev |developer"},
			{"fix", "bug fix| fix "},
			{"picture", "resolution|720p|mlaa|fxaa|ssao|msaa|occlusion|blur|bloom|depth|dof|shadow|lighting|dynamic light|reflection|refraction|fov|field of view|draw distance|filter|grain|"
				"vignette| fog|color|post-processing|post processing|post on spu|mesh trimming|mesh-trimming|visual|effects|hud|brightness|rendering|stage quality|score bubble"},
			{"cheat", "infinite|unlimited|invincib|god mode|demigod|1-hit|instagib|unlock|no damage|no fall damage|vehicle damage|weapon damage|weapon degradation|no reload|multiplier| max |"
				"never de|never ch|never fail|always level|can always|always succeeds|souls after|moon gravity|ammo|bullet count|stealing|casino ban|lucky|any password|perfect v.a.t.s|speed limit|level up"},
		};
		for (const auto& [kind, some] : words)
			for (const std::string& word : fmt::split(some, {"|"}))
				if (name.find(word) != umax)
					return kind;
		return "other";
	}

	// Whether RPCS3 will find what the patch changes. PROGRAMS are the hashes of the game's
	bool is_for(const Entry& entry, const std::set<std::string>& programs)
	{
		return std::any_of(entry.parts.begin(), entry.parts.end(), [&](const Info* part)
		{
			const usz at = part->hash.find("PPU-");
			// Of its libraries and the other processor's programs nothing is known beforehand
			return at == umax || programs.contains(part->hash.substr(at));
		});
	}

	std::string patches_json(const std::string& id, const std::string& version, bool all, const std::set<std::string>& programs)
	{
		patch_engine::patch_map list;
		// A patch that isn't right is left out, and the rest is still good
		patch_engine::load(list, list_file(), "", true);
		if (list.empty())
			return {};
		std::string json;
		const Entries found = patches_for(list, id, version);
		// Not if the list knows one of the programs: the other patches are for more of them, which may be hidden in an archive.
		// And not if one can't be read, as it may be the one
		const bool checked = !programs.contains("?") && std::none_of(found.begin(), found.end(), [&](const auto& one)
		{
			return std::get<0>(one.first) == Fit::yes && std::any_of(one.second.parts.begin(), one.second.parts.end(), [&](const Info* part)
			{
				const usz at = part->hash.find("PPU-");
				return at != umax && programs.contains(part->hash.substr(at));
			});
		});
		for (const auto& [key, entry] : found)
		{
			const auto& [group, other, name] = key;
			const Fit fit = group == Fit::yes && checked && !is_for(entry, programs) ? Fit::other_program : group;
			if (fit != Fit::yes && !all)
				continue;
			// The newest part speaks for all
			std::vector<const Info*> parts(entry.parts.begin(), entry.parts.end());
			std::stable_sort(parts.begin(), parts.end(), [](const Info* a, const Info* b)
			{
				bool ok = false;
				return utils::compare_versions(a->patch_version, b->patch_version, ok) > 0 && ok;
			});
			const auto first = [&](const std::string Info::*text) -> std::string
			{
				for (const Info* part : parts)
					if (!(part->*text).empty())
						return part->*text;
				return {};
			};
			std::string notes = first(&Info::notes);
			while (!notes.empty() && static_cast<u8>(notes.back()) <= ' ')
				notes.pop_back();
			json += (json.empty() ? "\n  {" : ",\n  {") + ("\n    \"name\": " + in_quotes(name)) + ",\n    \"description\": " + in_quotes(notes) + ",\n    \"author\": " + in_quotes(first(&Info::author)) + ",\n    \"kind\": \"" + kind_of(name) + "\",\n    \"default\": false" +
				",\n    \"version\": " + in_quotes(first(&Info::patch_version)) + ",\n    \"for_version\": " + (entry.matched == patch_key::all ? "null" : in_quotes(entry.matched)) +
				",\n    \"group\": " + in_quotes(first(&Info::patch_group)) + ",\n    \"values\": [" + values_json(entry) + "]" +
				(!all ? "" : ",\n    \"fits\": "s + (fit == Fit::other_version || fit == Fit::other_program ? "false" : "true") + ",\n    \"every_game\": " + (fit == Fit::every_game ? "true" : "false")) + "\n  }";
		}
		return "[" + json + "\n]\n";
	}

	// What a value is to be: a choice's name, or a number
	bool set_value(Value& value, const std::string& text)
	{
		for (const auto& choice : value.allowed_values)
		{
			if (is_choice(value) && choice.label == text)
			{
				value.value = choice.value;
				return true;
			}
		}
		f64 wanted = 0;
		const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), wanted);
		if (error != std::errc{} || end != text.data() + text.size() || !std::isfinite(wanted) || (is_whole(value) && wanted != std::floor(wanted)))
			return false;
		if (is_choice(value) ? std::none_of(value.allowed_values.begin(), value.allowed_values.end(), [&](const auto& choice) { return choice.value == wanted; }) : wanted < value.min || wanted > value.max)
			return false;
		value.value = wanted;
		return true;
	}

	// Writes the chosen patches where RPCS3 looks for its list, and which are on: all of them. The answer is what to tell in
	// the log, a line each
	std::string write_chosen(const std::vector<Patch>& chosen, const std::string& id, const std::string& version, const std::string& file)
	{
		patch_engine::patch_map list, small;
		patch_engine::load(list, list_file(), "", true);
		auto found = patches_for(list, id, version);
		std::string told;
		std::set<std::string> groups;
		for (const Patch& patch : chosen)
		{
			auto at = found.find({Fit::yes, {}, patch.name});
			if (at == found.end())
				at = found.find({Fit::every_game, {}, patch.name});
			if (at == found.end())
			{
				told += "There is no patch \"" + plain_name(patch.name) + "\" for " + id + " " + version + "\n";
				continue;
			}
			std::set<std::string> own_groups;
			for (const Info* part : at->second.parts)
				if (!part->patch_group.empty())
					own_groups.insert(part->patch_group);
			if (std::any_of(own_groups.begin(), own_groups.end(), [&](const std::string& group) { return groups.contains(group); }))
			{
				told += "The patch \"" + plain_name(patch.name) + "\" is left out: another one of its group is on\n";
				continue;
			}
			groups.merge(own_groups);
			std::set<std::string> good_values;
			for (Info* part : at->second.parts)
			{
				auto values = part->default_config_values;
				for (const auto& [name, text] : patch.values)
					if (const auto value = values.find(name); value != values.end() && set_value(value->second, text))
						good_values.insert(name);
				turn_on(*part, id, version, values);
				auto& container = small[part->hash];
				container.hash = part->hash;
				container.version = part->version;
				container.patch_info_map[part->description] = *part;
			}
			for (const auto& [name, text] : patch.values)
				if (!good_values.contains(name))
					told += "The patch \"" + plain_name(patch.name) + "\" can't have " + plain_name(name) + "=" + plain_name(text) + "\n";
			told += "The patch \"" + plain_name(patch.name) + "\" is on\n";
		}
		if (!small.empty())
		{
			if (!patch_engine::save_patches(small, file))
				return "The patches can't be written\n";
			patch_engine::save_config(small);
		}
		return told;
	}
}

int command_patches(const std::string& path, bool all)
{
	const std::vector<Game> games = games_at(path);
	if (games.size() > 1)
		fail("several-games", fmt::format("there are %d games at %s: choose one", games.size(), path));
	const Game& game = games[0];
	std::string json = "[]\n";
	if (fs::stat_t about{}; !game.id.empty() && fs::get_stat(list_file(), about))
	{
		std::string list, hashes;
		if (about.size <= most_bytes)
			list = fs::file(list_file()).to_string();
		// Only for a game the list has. If it fails, the patches are shown all the same
		if (list.find(game.id) != umax && !in_child([&] { return programs_of(game, list); }, hashes))
			hashes = "?";
		const std::vector<std::string> programs = fmt::split(hashes, {"\n"});
		if (list.empty() || !in_child([&] { return patches_json(game.id, game.update.empty() ? game.version : game.update, all, {programs.begin(), programs.end()}); }, json) || json.empty())
			fail("bad-patches", list_file() + " isn't a list of RPCS3's patches, or it is damaged");
	}
	say(json);
	leave(0);
}

std::vector<std::string> turn_on_patches(const std::vector<Patch>& chosen, const Game& game)
{
	const std::string file = patch_engine::get_patches_path() + "patch.yml", config = patch_engine::get_patch_config_path();
	const auto forget = [&]
	{
		fs::remove_file(config);
		fs::remove_file(file);
		return !fs::exists(config);
	};
	if (!forget())
		fail("data-folder", config + " can't be replaced");
	if (chosen.empty())
		return {};
	fs::stat_t about{};
	if (!fs::get_stat(list_file(), about))
		return {"There is no list of patches at " + list_file()};
	fs::create_path(patch_engine::get_patches_path());
	std::string told;
	if (about.size > most_bytes || !in_child([&] { return write_chosen(chosen, game.id, game.update.empty() ? game.version : game.update, file); }, told, true))
	{
		forget();
		return {"The list of patches can't be read, so none is on"};
	}
	return fmt::split(told, {"\n"});
}
