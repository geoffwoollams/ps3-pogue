// The console's own software and packages
#include "stdafx.h"
#include "common.h"
#include "games.h"

#include "Crypto/key_vault.h"
#include "Crypto/unpkg.h"
#include "Crypto/unself.h"
#include "Emu/VFS.h"
#include "Emu/System.h"
#include "Emu/vfs_config.h"
#include "Loader/PUP.h"
#include "Loader/TAR.h"
#include "Utilities/Thread.h"

#include <deque>
#include <iostream>
#include <thread>

LOG_CHANNEL(pogue_log, "POGUE");

namespace
{
	void tell_progress(bool wanted, usz done, usz total)
	{
		if (wanted)
			say(fmt::format("{\"progress\": {\"step\": \"install\", \"done\": %d, \"total\": %d}}\n", done, total));
	}

	[[noreturn]] void bad_firmware(const std::string& why)
	{
		pogue_log.error("firmware: %s", why);
		fail("bad-firmware", "the firmware file is damaged or incomplete: " + why);
	}

	// Taken from RPCS3's main_window::HandlePupInstallation, without its windows
	void install_firmware(const std::string& path, bool progress)
	{
		fs::file file(path);
		if (!file || fs::is_dir(path))
			fail("missing", path + " can't be read");
		pup_object pup(std::move(file));
		switch (static_cast<pup_error>(pup))
		{
		case pup_error::ok: break;
		case pup_error::header_read:
		case pup_error::header_magic: fail("not-firmware", path + " isn't a PlayStation 3 firmware file (PS3UPDAT.PUP)");
		case pup_error::expected_size: bad_firmware("it is cut short");
		case pup_error::hash_mismatch: bad_firmware("its contents don't match their checksums");
		default: bad_firmware("it can't be read");
		}

		const fs::file packages = pup.get_file(0x300);
		if (!packages || !packages.size() || !pup.get_file(0x100))
			bad_firmware("there are no packages in it");

		fs::device_stat space{};
		const std::string target = g_cfg_vfs.get_dev_flash();
		if (fs::statfs(target, space) && space.avail_free < 2 * packages.size())
			fail("disk-full", fmt::format("the firmware needs %d MB of free space", 2 * packages.size() / 1'000'000));

		tar_object tar(packages);
		std::vector<std::string> names = tar.get_filenames();
		std::erase_if(names, [](const std::string& name) { return name.find("dev_flash_") == umax; });
		if (names.empty())
			bad_firmware("there are no packages in it");

		// Its version is the last file it needs: without it, an installation that was cut short doesn't count
		fs::remove_file(target + "vsh/etc/version.txt");
		vfs::mount("/dev_flash", target);

		std::string problem;
		named_thread worker("Firmware Installer", [&]
		{
			usz done = 0;
			for (const std::string& name : names)
			{
				tell_progress(progress, done++, names.size());
				auto stream = tar.get_file(name);
				if (stream->m_file_handler)
					stream->m_file_handler->handle_file_op(*stream, 0, stream->get_size(umax), nullptr);
				const fs::file package = fs::make_stream(std::move(stream->data));

				SCEDecrypter decrypter(package);
				if (!decrypter.LoadHeaders() || !decrypter.LoadMetadata(SCEPKG_ERK, SCEPKG_RIV) || !decrypter.DecryptData())
				{
					problem = "a package can't be decrypted";
					return;
				}
				const auto parts = decrypter.MakeFile();
				if (parts.size() < 3)
				{
					problem = "a package can't be unpacked";
					return;
				}
				tar_object files(parts[2]);
				// Names go through the console's folders, and one of them is the whole disk while no game runs
				for (const std::string& file : files.get_filenames())
				{
					const std::vector<std::string> steps = fmt::split(file, {"/"});
					if (!file.starts_with("dev_flash/") || std::find(steps.begin(), steps.end(), "..") != steps.end())
					{
						problem = "a package has a file that isn't the firmware's";
						return;
					}
				}
				if (!files.extract())
				{
					problem = "a package can't be written";
					return;
				}
			}
			tell_progress(progress, done, names.size());
		});
		worker();
		if (!problem.empty())
		{
			fs::remove_file(target + "vsh/etc/version.txt");
			bad_firmware(problem);
		}
	}

	void core_without_window()
	{
		open_data();
		without_window();
		start_core();
	}
}

int command_firmware(const std::string& path, bool progress)
{
	if (!path.empty())
	{
		core_without_window();
		install_firmware(path, progress);
		if (firmware_version().empty())
			bad_firmware("it says no version");
	}
	const std::string version = firmware_version();
	say("{\"version\": " + (version.empty() ? "null" : in_quotes(version)) + "}\n");
	leave(0);
}

int command_install(const std::string& path, bool progress)
{
	std::vector<std::string> files;
	if (fs::is_dir(path))
	{
		for (const auto& entry : fs::dir(path))
			if (!entry.is_directory && fmt::to_lower(entry.name).ends_with(".pkg"))
				files.push_back(path + "/" + entry.name);
		std::sort(files.begin(), files.end());
	}
	else
	{
		files.push_back(path);
	}
	if (files.empty())
		fail("not-package", "there are no .pkg files in " + path);

	core_without_window();
	std::deque<package_reader> readers;
	usz size = 0;
	for (const std::string& file : files)
	{
		if (!readers.emplace_back(file).is_valid())
			fail("not-package", file + " isn't a package for the PlayStation 3, or it is damaged or incomplete");
		size += readers.back().file().size();
	}
	fs::device_stat space{};
	if (fs::statfs(data_folder(), space) && space.avail_free < size + size / 10)
		fail("disk-full", fmt::format("it needs %d MB of free space", (size + size / 10) / 1'000'000));

	package_install_result result{};
	std::deque<std::string> programs;
	named_thread worker("PKG Installer", [&] { result = package_reader::extract_data(readers, programs, false); });
	int told = -1;
	while (std::this_thread::sleep_for(20ms), worker <= thread_state::aborting)
	{
		int percent = 0;
		for (const auto& reader : readers)
			percent += reader.get_progress(100);
		percent /= static_cast<int>(readers.size());
		if (std::exchange(told, percent) != percent)
			tell_progress(progress, percent, 100);
	}
	worker();
	if (result.error == package_install_result::error_type::app_version)
		fail("wrong-version", "this update is for another version of the game: it needs " + result.version.expected + ", and " + (result.version.installed.empty() ? "none" : result.version.installed) + " is installed");
	if (result.error != package_install_result::error_type::no_error)
		fail("install-failed", "the package couldn't be installed: it may be damaged, or the disk full");

	std::string json;
	for (auto& reader : readers)
	{
		const std::string id = std::string(psf::get_string(reader.get_psf(), "TITLE_ID", ""));
		json += (json.empty() ? "" : ", ") + ("{\"id\": " + in_quotes(id)) + ", \"name\": " + in_quotes(plain_name(psf::get_string(reader.get_psf(), "TITLE", ""))) +
			", \"version\": " + in_quotes(plain_name(psf::get_string(reader.get_psf(), "APP_VER", ""))) + ", \"category\": " + in_quotes(plain_name(psf::get_string(reader.get_psf(), "CATEGORY", ""))) +
			", \"path\": " + in_quotes(reader.get_install_path()) + "}";
	}
	say("{\"installed\": [" + json + "]}\n");
	leave(0);
}
