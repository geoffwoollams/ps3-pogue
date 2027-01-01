// Where the end of the game's output that goes into the log begins (src/crash.h)
#include "../src/crash.h"

#include <cstdio>
#include <string_view>

int main()
{
	const auto from = [](std::string_view text, bool more_before)
	{
		return text.substr(crash::tail_start(text.data(), text.size(), more_before));
	};
	const bool good = from("one\ntwo\n", false) == "one\ntwo\n" && from("ne\ntwo\n", true) == "two\n" && from("\ntwo\n", true) == "two\n" &&
		from("xlong", true) == "long" && from("", true) == "" && from("", false) == "";
	std::puts(good ? "ok" : "wrong");
	return !good;
}
