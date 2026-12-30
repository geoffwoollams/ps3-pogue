#include "stdafx.h"
#include "common.h"
#include "games.h"

#include "Crypto/sha1.h"
#include "Crypto/unpkg.h"
#include "Crypto/unself.h"
#include "Loader/ELF.h"
#include "Loader/ISO.h"
#include "Loader/PSF.h"

#include <sys/stat.h>

std::string plain_name(std::string_view text)
{
	std::string out;
	for (const char c : text)
	{
		if (static_cast<u8>(c) > ' ')
			out += c;
		else if (!out.empty() && out.back() != ' ')
			out += ' ';
	}
	while (!out.empty() && out.back() == ' ')
		out.pop_back();
	return out;
}

namespace
{
	constexpr u64 most_icon = 8 * 1024 * 1024;

	const char* const languages[] = {"ja", "en", "fr", "es", "de", "it", "nl", "pt", "ru", "ko", "zh-TW", "zh", "fi", "sv", "da", "no", "pl", "pt-BR", "en-GB", "tr"};

	std::string lower_end(const std::string& path)
	{
		const usz dot = path.find_last_of("./");
		return dot == umax || path[dot] == '/' ? "" : fmt::to_lower(path.substr(dot + 1));
	}

	// "04.5000" is 4.50
	std::string plain_version(std::string text)
	{
		if (text.starts_with('0') && text.size() > 1 && text[1] != '.')
			text.erase(0, 1);
		if (const usz dot = text.find('.'); dot != umax && text.size() > dot + 3)
			text.resize(dot + 3);
		return text;
	}

	void read_facts(const psf::registry& sfo, Game& game)
	{
		game.id = plain_name(psf::get_string(sfo, "TITLE_ID"));
		game.name = plain_name(psf::get_string(sfo, "TITLE"));
		game.version = plain_name(psf::get_string(sfo, "APP_VER"));
		if (game.version.empty())
			game.version = plain_name(psf::get_string(sfo, "VERSION"));
		game.category = plain_name(psf::get_string(sfo, "CATEGORY"));
		game.firmware = plain_version(plain_name(psf::get_string(sfo, "PS3_SYSTEM_VER")));
		for (usz i = 0; i < std::size(languages); i++)
			if (const std::string name = plain_name(psf::get_string(sfo, fmt::format("TITLE_%02d", i))); !name.empty())
				game.names.emplace_back(languages[i], name);
	}

	std::string png(const fs::file& file)
	{
		if (!file || file.size() < 8 || file.size() > most_icon)
			return {};
		std::string bytes = file.to_string();
		return bytes.starts_with("\x89PNG") ? bytes : std::string{};
	}

	// PS3_GAME with what belongs to it, or the folder of an installed game
	bool folder_game(const std::string& path, std::vector<Game>& out)
	{
		const bool disc = fs::is_file(path + "/PS3_GAME/PARAM.SFO");
		const std::string inside = disc ? path + "/PS3_GAME" : path;
		if (!disc && !(fs::is_file(path + "/PARAM.SFO") && fs::is_file(path + "/USRDIR/EBOOT.BIN")))
			return false;
		Game game;
		const fs::file sfo(inside + "/PARAM.SFO");
		if (!sfo || sfo.size() > 1024 * 1024)
			return false;
		read_facts(psf::load_object(sfo, "PARAM.SFO"), game);
		if (game.id.empty())
			return false;
		// PS3_GAME itself was given
		const bool in_disc = !disc && path.ends_with("/PS3_GAME");
		game.path = in_disc ? path.substr(0, path.size() - 9) : path;
		game.kind = disc || in_disc ? "disc" : "installed";
		game.icon = png(fs::file(inside + "/ICON0.PNG"));
		if (fs::is_file(inside + "/USRDIR/EBOOT.BIN"))
			game.boot = game.path;
		for (const char* folder : {"/PKGDIR", "/INSDIR"})
			if (fs::is_dir(inside + folder))
				for (const auto& entry : fs::dir(inside + folder))
					if (entry.is_directory && fs::is_file(inside + folder + "/" + entry.name + "/INSTALL.PKG"))
						game.extras.push_back(inside + folder + "/" + entry.name + "/INSTALL.PKG");
		std::sort(game.extras.begin(), game.extras.end());
		out.push_back(std::move(game));
		return true;
	}

	// An image that wasn't copied to its end. A few empty blocks left out at the end are harmless.
	bool is_cut(const std::string& path)
	{
		const fs::file file(path);
		u32 blocks = 0;
		return !file || file.read_at(16 * 2048 + 80, &blocks, sizeof(blocks)) != sizeof(blocks) || file.size() + 1024 * 1024 < blocks * 2048ull;
	}

	bool image_game(const std::string& path, std::vector<Game>& out)
	{
		iso_archive image(path);
		if (!image.is_valid() || !image.exists("PS3_GAME/PARAM.SFO"))
			return false;
		Game game;
		read_facts(image.open_psf("PS3_GAME/PARAM.SFO"), game);
		game.path = path;
		game.kind = "image";
		if (auto icon = image.open("PS3_GAME/ICON0.PNG"))
		{
			fs::file file;
			file.reset(std::move(icon));
			game.icon = png(file);
		}
		switch (image.get_key_status())
		{
		case iso_key_status::OK: game.key = "ok"; break;
		case iso_key_status::MISSING: game.key = "missing"; break;
		case iso_key_status::INVALID: game.key = "invalid"; break;
		}
		if (game.key == "ok" && image.exists("PS3_GAME/USRDIR/EBOOT.BIN") && !is_cut(path))
			game.boot = path;
		out.push_back(std::move(game));
		return true;
	}

	bool package_game(const std::string& path, std::vector<Game>& out)
	{
		package_reader reader(path);
		if (!reader.is_valid())
			return false;
		Game game;
		read_facts(reader.get_psf(), game);
		game.path = path;
		game.kind = "package";
		if (game.id.empty())
		{
			// "UP9000-BCUS98296_00-..."
			const std::string content = plain_name(std::string_view(reader.get_header().title_id, strnlen(reader.get_header().title_id, sizeof(reader.get_header().title_id))));
			if (content.size() >= 16 && content[6] == '-')
				game.id = content.substr(7, 9);
		}
		if (game.name.empty())
			game.name = game.id;
		if (!game.id.empty() && game.id.find('/') == umax)
		{
			const std::string installed = data_folder() + "/rpcs3/dev_hdd0/game/" + game.id;
			if (fs::is_file(installed + "/USRDIR/EBOOT.BIN"))
				game.boot = installed;
			game.icon = png(fs::file(installed + "/ICON0.PNG"));
		}
		out.push_back(std::move(game));
		return true;
	}

	bool program_game(const std::string& path, std::vector<Game>& out)
	{
		const fs::file file(path);
		char magic[4]{};
		if (!file || file.read(magic, 4) != 4 || (std::memcmp(magic, "\x7f" "ELF", 4) && std::memcmp(magic, "SCE\0", 4)))
			return false;
		if (magic[0] == '\x7f')
		{
			// 64 bits, big endian, PowerPC
			u8 head[20]{};
			file.seek(0);
			if (file.read(head, 20) != 20 || head[4] != 2 || head[5] != 2 || head[18] != 0 || head[19] != 21)
				return false;
		}
		Game game;
		game.path = game.boot = path;
		game.kind = "program";
		game.name = path.substr(path.find_last_of('/') + 1);
		game.name = game.name.substr(0, game.name.find_last_of('.'));
		out.push_back(std::move(game));
		return true;
	}

	bool one_file(const std::string& path, std::vector<Game>& out)
	{
		const std::string end = lower_end(path);
		if (end == "iso" || end == "img" || end == "bin")
			return image_game(path, out);
		if (end == "pkg")
			return package_game(path, out);
		if (end == "elf" || end == "self")
			return program_game(path, out);
		return false;
	}

	// The version RPCS3 starts in place of the game's own, because an update is installed: as it decides that itself
	void look_for_update(Game& game)
	{
		if (game.id.empty() || game.id.find('/') != umax || game.id.starts_with('.') || (game.kind != "disc" && game.kind != "image" && game.kind != "package"))
			return;
		const std::string installed = data_folder() + "/rpcs3/dev_hdd0/game/" + game.id;
		const fs::file sfo(installed + "/PARAM.SFO");
		if (!sfo || sfo.size() > 1024 * 1024 || !fs::is_file(installed + "/USRDIR/EBOOT.BIN"))
			return;
		Game there;
		read_facts(psf::load_object(sfo, "PARAM.SFO"), there);
		if (there.id == game.id && (there.category == "GD" || game.kind == "package") && there.version != game.version)
			game.update = there.version;
	}

	void look(const std::string& path, int depth, int& left, std::vector<Game>& out)
	{
		if (folder_game(path, out) || depth > 12)
			return;
		std::vector<std::string> folders;
		for (const auto& entry : fs::dir(path))
		{
			if (entry.name == "." || entry.name == ".." || --left < 0)
				continue;
			const std::string inside = path + "/" + entry.name;
			struct ::stat about{};
			if (::lstat(inside.c_str(), &about) != 0 || S_ISLNK(about.st_mode))
				continue; // it may lead round in a circle
			if (entry.is_directory)
				folders.push_back(inside);
			else if (lower_end(inside) != "bin" && lower_end(inside) != "img")
				one_file(inside, out);
		}
		std::sort(folders.begin(), folders.end());
		for (const std::string& folder : folders)
			look(folder, depth + 1, left, out);
	}

	// As ppu_load_exec makes it. Empty: no program of the console's main processor. "?": it can't be read
	std::string program_hash(const fs::file& file)
	{
		char magic[4]{};
		if (!file || file.read_at(0, magic, 4) != 4)
			return "?";
		fs::file plain;
		if (!std::memcmp(magic, "SCE\0", 4) && !(plain = decrypt_self(file)))
			return "?";
		const ppu_exec_object program(plain ? plain : file);
		switch (program.get_error())
		{
		case elf_error::ok: break;
		case elf_error::header_class:
		case elf_error::header_machine:
		case elf_error::header_type: return {};
		default: return "?";
		}
		sha1_context sha;
		sha1_starts(&sha);
		const auto add = [&](const auto& number) { sha1_update(&sha, reinterpret_cast<const u8*>(&number), sizeof(number)); };
		for (const auto& part : program.progs)
		{
			add(part.p_type);
			add(part.p_flags);
			if (part.p_type != 1u || !part.p_memsz)
				continue;
			add(part.p_vaddr);
			add(part.p_memsz);
			sha1_update(&sha, part.bin.data(), part.bin.size());
		}
		u8 sum[20];
		sha1_finish(&sha, sum);
		std::string hash = "PPU-";
		for (const u8 byte : sum)
			hash += fmt::format("%02x", byte);
		return hash;
	}

	bool is_program(const std::string& name)
	{
		const std::string end = lower_end(name);
		return name == "EBOOT.BIN" || end == "self" || end == "elf";
	}

	void programs_in(const std::string& folder, int depth, std::vector<std::string>& out)
	{
		for (const auto& entry : fs::dir(folder))
		{
			if (entry.name == "." || entry.name == "..")
				continue;
			const std::string inside = folder + "/" + entry.name;
			struct ::stat about{};
			if (::lstat(inside.c_str(), &about) != 0 || S_ISLNK(about.st_mode))
				continue;
			if (entry.is_directory && depth < 6)
				programs_in(inside, depth + 1, out);
			else if (!entry.is_directory && is_program(entry.name))
				out.push_back(inside);
		}
	}

	void programs_in(const iso_fs_node& folder, const std::string& path, int depth, std::vector<std::string>& out)
	{
		for (const auto& node : folder.children)
		{
			const std::string inside = path + "/" + node->metadata.name;
			if (node->metadata.is_directory && depth < 6)
				programs_in(*node, inside, depth + 1, out);
			else if (!node->metadata.is_directory && is_program(node->metadata.name))
				out.push_back(inside);
		}
	}

	// From one process to the other: a count of bytes, then the bytes
	void pack(std::string& out, const std::string& text)
	{
		const u32 size = static_cast<u32>(text.size());
		out.append(reinterpret_cast<const char*>(&size), sizeof(size));
		out += text;
	}

	struct Unpacker
	{
		std::string_view bytes;
		bool good = true;

		std::string next()
		{
			u32 size = 0;
			if (bytes.size() >= sizeof(size))
				std::memcpy(&size, bytes.data(), sizeof(size));
			else
				good = false;
			if (!good || bytes.size() - sizeof(size) < size)
			{
				good = false;
				return {};
			}
			std::string text(bytes.substr(sizeof(size), size));
			bytes.remove_prefix(sizeof(size) + size);
			return text;
		}
		usz count() { return std::min<usz>(std::strtoul(next().c_str(), nullptr, 10), 100'000); }
	};

	constexpr std::string Game::*texts[] = {&Game::path, &Game::kind, &Game::id, &Game::name, &Game::version, &Game::category, &Game::firmware, &Game::key, &Game::icon, &Game::boot, &Game::update};
}

std::vector<Game> find_games(const std::string& path)
{
	std::vector<Game> out;
	if (!fs::is_dir(path))
	{
		// The program itself was given
		if (path.ends_with("/PS3_GAME/USRDIR/EBOOT.BIN"))
			folder_game(path.substr(0, path.size() - 26), out);
		else if (path.ends_with("/USRDIR/EBOOT.BIN"))
			folder_game(path.substr(0, path.size() - 17), out);
		if (out.empty() && !one_file(path, out))
			program_game(path, out);
	}
	else if (!path.ends_with("/PS3_GAME") || !folder_game(path.substr(0, path.size() - 9), out))
	{
		int left = 200'000;
		look(path, 0, left, out);
	}
	for (Game& game : out)
		look_for_update(game);
	return out;
}

std::string programs_of(const Game& game, const std::string& list)
{
	std::string hashes;
	int left = 100;
	// The one that is started first, as it is nearly always the one; then the others
	const auto look = [&](std::vector<std::string>& files, const std::string& first, const std::function<fs::file(const std::string&)>& open)
	{
		std::sort(files.begin(), files.end(), [&](const std::string& a, const std::string& b) { return std::pair(a != first, a) < std::pair(b != first, b); });
		for (const std::string& path : files)
		{
			const std::string hash = left-- > 0 ? program_hash(open(path)) : "?";
			if (hash.empty())
				continue;
			hashes += hash + "\n";
			if (list.find(hash) != umax)
				return true;
		}
		return false;
	};
	const auto look_in = [&](const std::string& folder)
	{
		std::vector<std::string> files;
		programs_in(folder, 0, files);
		return look(files, folder + "/EBOOT.BIN", [](const std::string& path) { return fs::file(path); });
	};
	if (game.boot.empty())
		return "?\n";
	if (game.kind == "program")
		return program_hash(fs::file(game.boot)) + "\n";
	if (!game.update.empty() && look_in(data_folder() + "/rpcs3/dev_hdd0/game/" + game.id + "/USRDIR"))
		return hashes;
	if (game.kind == "image")
	{
		iso_archive image(game.boot);
		std::vector<std::string> files;
		if (const iso_fs_node* folder = image.retrieve("PS3_GAME/USRDIR"))
			programs_in(*folder, "PS3_GAME/USRDIR", 0, files);
		look(files, "PS3_GAME/USRDIR/EBOOT.BIN", [&](const std::string& path)
		{
			fs::file file;
			if (auto found = image.open(path))
				file.reset(std::move(found));
			return file;
		});
	}
	else
	{
		look_in(game.boot + (fs::is_dir(game.boot + "/PS3_GAME") ? "/PS3_GAME/USRDIR" : "/USRDIR"));
	}
	return hashes;
}

std::vector<Game> games_at(const std::string& path)
{
	std::string bytes;
	const bool good = in_child([&]
	{
		std::string out;
		const std::vector<Game> found = find_games(path);
		pack(out, std::to_string(found.size()));
		for (const Game& game : found)
		{
			for (const auto text : texts)
				pack(out, game.*text);
			pack(out, std::to_string(game.names.size()));
			for (const auto& [language, name] : game.names)
			{
				pack(out, language);
				pack(out, name);
			}
			pack(out, std::to_string(game.extras.size()));
			for (const std::string& extra : game.extras)
				pack(out, extra);
		}
		return out;
	}, bytes);
	Unpacker in{bytes};
	std::vector<Game> games;
	if (good)
	{
		games.resize(in.count());
		for (Game& game : games)
		{
			for (const auto text : texts)
				game.*text = in.next();
			for (usz n = in.count(); n; n--)
			{
				std::string language = in.next(), name = in.next();
				game.names.emplace_back(std::move(language), std::move(name));
			}
			for (usz n = in.count(); n; n--)
				game.extras.push_back(in.next());
		}
	}
	if (!good || !in.good)
		fail("damaged", path + " can't be read: it is damaged");
	if (games.empty())
	{
		const std::string end = lower_end(path);
		if (!fs::is_dir(path) && end == "pkg")
			fail("damaged", path + " is damaged or incomplete, or not a PlayStation 3 package");
		if (!fs::is_dir(path) && (end == "7z" || end == "zip" || end == "rar" || end == "chd" || end == "cso"))
			fail("unsupported-image", "." + end + " files have to be unpacked first");
		fail("not-playstation", "there is no PlayStation 3 game at " + path);
	}
	return games;
}

int command_info(const std::string& path, const std::string& icons)
{
	if (!icons.empty() && !fs::create_path(icons) && !fs::is_dir(icons))
		fail("data-folder", icons + " can't be made");
	std::string json;
	for (const Game& game : games_at(path))
	{
		json += (json.empty() ? "\n  {" : ",\n  {") + ("\n    \"path\": " + in_quotes(game.path)) + ",\n    \"kind\": " + in_quotes(game.kind) + ",\n    \"id\": " + in_quotes(game.id) +
			",\n    \"name\": " + in_quotes(game.name) + ",\n    \"names\": {";
		for (usz i = 0; i < game.names.size(); i++)
			json += (i ? ", " : "") + in_quotes(game.names[i].first) + ": " + in_quotes(game.names[i].second);
		json += "},\n    \"version\": " + in_quotes(game.version) + (game.update.empty() ? "" : ",\n    \"update\": " + in_quotes(game.update)) + ",\n    \"category\": " + in_quotes(game.category) + ",\n    \"firmware\": " + in_quotes(game.firmware) +
			",\n    \"playable\": " + (game.boot.empty() ? "false" : "true");
		if (!game.key.empty())
			json += ",\n    \"key\": " + in_quotes(game.key);
		if (!game.extras.empty())
		{
			json += ",\n    \"packages\": [";
			for (usz i = 0; i < game.extras.size(); i++)
				json += (i ? ", " : "") + in_quotes(game.extras[i]);
			json += "]";
		}
		if (!icons.empty())
		{
			std::string icon;
			if (!game.icon.empty())
			{
				std::string name;
				for (const char c : game.id.empty() ? game.name : game.id)
					name += std::isalnum(static_cast<u8>(c)) || c == '-' ? c : '_';
				icon = icons + "/" + name + ".png";
				fs::pending_file file(icon);
				if (!file.file || file.file.write(game.icon.data(), game.icon.size()) != game.icon.size() || !file.commit())
					fail("data-folder", icon + " can't be written");
			}
			json += ",\n    \"icon\": " + (icon.empty() ? "null" : in_quotes(icon));
		}
		json += "\n  }";
	}
	say("[" + json + "\n]\n");
	leave(0);
}
