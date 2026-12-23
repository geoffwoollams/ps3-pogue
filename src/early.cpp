// What has to be so before RPCS3's own objects are made, which is before main(): they look for its folders, and print
#include "common.h"

#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

namespace
{
	int s_out = STDOUT_FILENO;
	char* s_config = nullptr;
	char* s_cache = nullptr;

	char* swap(const char* name, const std::string& value)
	{
		const char* old = std::getenv(name);
		char* kept = old ? ::strdup(old) : nullptr;
		::setenv(name, value.c_str(), 1);
		return kept;
	}

	void put_back(const char* name, const char* value)
	{
		value ? ::setenv(name, value, 1) : ::unsetenv(name);
	}

	[[gnu::constructor(101)]] void early()
	{
		// Only say() writes to where Pogue reads
		s_out = ::fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
		if (const int nothing = ::open("/dev/null", O_WRONLY | O_CLOEXEC); nothing >= 0)
			::dup2(nothing, STDOUT_FILENO);
		s_config = swap("XDG_CONFIG_HOME", data_folder());
		s_cache = swap("XDG_CACHE_HOME", data_folder() + "/cache");
	}
}

int out_file()
{
	return s_out;
}

void restore_environment()
{
	put_back("XDG_CONFIG_HOME", s_config);
	put_back("XDG_CACHE_HOME", s_cache);
}
