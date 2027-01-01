#include "stdafx.h"
#include "common.h"
#include "watch.h"

#include <cstdio>
#include <fcntl.h>
#include <filesystem>
#include <linux/fs.h>
#include <mutex>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

// A data folder can have links to files and folders of another one, so that several copies of the program share what is large.
// Before RPCS3 changes anything, here is made sure that it isn't the other's: what is behind such a link is copied first, and a
// folder becomes one of this data folder with links to what is in it. Links to anywhere else are followed as ever.
// A file that has several names on the disk (hard links) may be another data folder's too, and is copied before it is written to.

LOG_CHANNEL(pogue_log, "POGUE");

namespace
{
	std::mutex s_mutex;

	std::string real(const std::string& path)
	{
		char* const found = ::realpath(path.c_str(), nullptr);
		const std::string out = found ? found : "";
		std::free(found);
		return out;
	}

	bool is_in(const std::string& path, const std::string& folder)
	{
		return path.starts_with(folder) && (path.size() == folder.size() || path[folder.size()] == '/');
	}

	std::string text_of(const std::string& link)
	{
		char text[PATH_MAX];
		const ssize_t size = ::readlink(link.c_str(), text, sizeof(text));
		if (size <= 0)
			return {};
		const std::string to(text, size);
		return std::filesystem::path(to[0] == '/' ? to : link.substr(0, link.rfind('/') + 1) + to).lexically_normal().string();
	}

	// Each data folder has a console-id once a game was started with it, and before that the lock and the console's folder
	bool is_data_folder(const std::string& path)
	{
		struct stat about;
		if (::stat((path + "/console-id").c_str(), &about) == 0)
			return true;
		return ::stat((path + "/lock").c_str(), &about) == 0 && S_ISREG(about.st_mode) && ::stat((path + "/rpcs3").c_str(), &about) == 0 && S_ISDIR(about.st_mode);
	}

	bool is_in_another(std::string path, const std::string& ours)
	{
		if (path.empty() || is_in(path, ours))
			return false;
		for (usz end; (end = path.rfind('/')) != umax && end > 0;)
		{
			path.resize(end);
			if (is_data_folder(path) && real(path) != ours)
				return true;
		}
		return false;
	}

	bool copy(int from, int to, off_t size)
	{
		if (::ioctl(to, FICLONE, from) == 0)
			return true;
		std::vector<char> some(1 << 20);
		for (off_t at = 0; at < size;)
		{
			const ssize_t got = ::pread(from, some.data(), some.size(), at);
			if (got < 0 && errno == EINTR)
				continue;
			if (got <= 0)
				return got == 0;
			for (ssize_t done = 0; done < got;)
			{
				const ssize_t put = ::pwrite(to, some.data() + done, got - done, at + done);
				if (put < 0 && errno != EINTR)
					return false;
				done += std::max<ssize_t>(put, 0);
			}
			at += got;
		}
		return true;
	}

	// Under this name until it is whole
	std::string unfinished(const std::string& path)
	{
		static u32 count = 0;
		const std::string folder = data_folder() + "/unfinished", beside = path.substr(0, path.rfind('/'));
		::mkdir(folder.c_str(), 0755);
		struct stat here{}, there{};
		if (::stat(folder.c_str(), &here) == 0 && ::stat(beside.c_str(), &there) == 0 && here.st_dev != there.st_dev)
			return fmt::format("%s/.unfinished-%d-%u", beside, ::getpid(), count++); // another disk
		return fmt::format("%s/%u", folder, count++);
	}

	bool own_file(const std::string& link, bool contents)
	{
		const int from = ::open(link.c_str(), O_RDONLY | O_CLOEXEC);
		struct stat about{};
		if (from < 0 || ::fstat(from, &about) != 0 || !S_ISREG(about.st_mode))
		{
			if (from >= 0)
				::close(from);
			errno = EACCES;
			return false;
		}
		const std::string made = unfinished(link);
		const int to = ::open(made.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		bool good = to >= 0 && (!contents || copy(from, to, about.st_size));
		if (good)
		{
			const timespec times[]{about.st_atim, about.st_mtim};
			::futimens(to, times);
			good = ::fchmod(to, (about.st_mode & 0777) | 0600) == 0;
		}
		// On the disk before it takes the link's place, or a power cut could leave less than there was
		if (good && contents && ::fsync(to) != 0)
			good = false;
		int problem = errno;
		::close(from);
		if (to >= 0 && ::close(to) != 0 && good)
			good = false, problem = errno;
		if (good && ::rename(made.c_str(), link.c_str()) != 0)
			good = false, problem = errno;
		if (!good)
			::unlink(made.c_str());
		errno = problem;
		return good;
	}

	bool own_folder(const std::string& link)
	{
		// By the link's own words, so that it can still be told whose they are
		const std::string target = text_of(link), made = unfinished(link);
		struct stat about{};
		std::error_code problem;
		if (::stat(link.c_str(), &about) != 0 || ::mkdir(made.c_str(), 0700) != 0)
			return false;
		for (std::filesystem::directory_iterator each(target, problem), end; !problem && each != end; each.increment(problem))
			if (::symlink(each->path().c_str(), (made + "/" + each->path().filename().string()).c_str()) != 0)
				problem.assign(errno, std::generic_category());
		if (!problem)
		{
			const timespec times[]{about.st_atim, about.st_mtim};
			::utimensat(AT_FDCWD, made.c_str(), times, 0);
			::chmod(made.c_str(), (about.st_mode & 0777) | 0700);
			// They change places at once, so that nothing is ever missing; not every disk can do that
			if (::syscall(SYS_renameat2, AT_FDCWD, made.c_str(), AT_FDCWD, link.c_str(), RENAME_EXCHANGE) == 0)
			{
				::unlink(made.c_str());
				return true;
			}
			if (::unlink(link.c_str()) == 0 && ::rename(made.c_str(), link.c_str()) == 0)
				return true;
			problem.assign(errno, std::generic_category());
			if (::symlink(target.c_str(), link.c_str())) {}
		}
		std::error_code ignored;
		std::filesystem::remove_all(made, ignored);
		errno = problem.value();
		return false;
	}

	// Removing and renaming only change the name
	bool own_name(const std::string& path, const struct stat& about, fs::change what)
	{
		using enum fs::change;
		if (!S_ISREG(about.st_mode) || about.st_nlink < 2 || what == add || what == remove || what == remove_folder)
			return true;
		if (!own_file(path, what != empty))
		{
			pogue_log.error("%s has another name on the disk, and can't be copied: %s", path, std::strerror(errno));
			return false;
		}
		pogue_log.notice("%s had another name on the disk: now it is a file of its own", path);
		return true;
	}

	bool own(const std::string& path, fs::change what)
	{
		watch::changes(path);
		using enum fs::change;
		const std::string& given = data_folder();
		static const std::string ours = real(given);
		if (ours.empty())
			return true;
		const std::string* top = is_in(path, given) ? &given : is_in(path, ours) ? &ours : nullptr;
		if (!top)
			return true;
		// Nothing will be changed then
		struct stat about;
		const bool there = ::lstat(path.c_str(), &about) == 0;
		if (what == add ? there : what != create && !there)
			return true;

		std::lock_guard lock(s_mutex);
		std::string at = ours;
		const std::vector<std::string> parts = fmt::split(std::string_view(path).substr(top->size()), {"/"});
		for (usz i = 0; i < parts.size(); i++)
		{
			const bool last = i + 1 == parts.size();
			if (parts[i] == ".")
				continue;
			if (parts[i] == "..")
			{
				if (at == ours || at.rfind('/') == 0)
					return true;
				at.resize(at.rfind('/'));
				continue;
			}
			const std::string next = at + "/" + parts[i];
			if (::lstat(next.c_str(), &about) != 0)
				return true;
			if (!S_ISLNK(about.st_mode))
			{
				at = next;
				if (last && !own_name(at, about, what))
					return false;
				continue;
			}
			// The link itself goes
			if (last && what == remove)
				return true;
			const std::string target = real(next);
			if (is_in(target, ours) || (!is_in_another(text_of(next), ours) && !is_in_another(target, ours)))
			{
				if (target.empty() || ::stat(target.c_str(), &about) != 0)
					return true;
				at = target;
				if (last && !own_name(at, about, what))
					return false;
				continue;
			}
			if (target.empty())
			{
				// It leads nowhere any more, and a new file would be made there
				if (last && (what == create || what == empty))
					::unlink(next.c_str());
				return true;
			}
			const bool folder = ::stat(next.c_str(), &about) == 0 && S_ISDIR(about.st_mode);
			if (!last && !folder)
				return true;
			if (last && (folder ? what != remove_folder && what != times : what == remove_folder))
				return true;
			if (!(folder ? own_folder(next) : own_file(next, what != empty)))
			{
				pogue_log.error("%s is another data folder's, and can't be copied: %s", next, std::strerror(errno));
				return false;
			}
			pogue_log.notice("%s was another data folder's: now it is a %s of this one", next, folder ? "folder" : "file");
			at = next;
		}
		return true;
	}

	[[maybe_unused]] const bool s_set = (fs::g_before_change = own, true);
}

void clear_unfinished()
{
	std::error_code ignored;
	std::filesystem::remove_all(data_folder() + "/unfinished", ignored);
}
