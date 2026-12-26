// ps3-pogue: RPCS3 without an interface of its own, for Pogue to run PlayStation 3 games with.
// GPL-2.0-only, as RPCS3 is.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A patch that was asked for, and the values for it
struct Patch
{
	std::string name;
	std::vector<std::pair<std::string, std::string>> values;
};

struct Options
{
	std::string path;
	std::string title;
	std::string wait_text = "Getting the game ready. This takes a few minutes the first time.";
	std::vector<std::pair<std::string, int>> players; // a controller's id, or "keyboard", and its player from 1
	std::map<std::string, std::string> settings;      // ours, by name
	std::vector<std::pair<std::string, std::string>> core; // RPCS3's: "Section/Name", value
	std::string recommended;                          // RPCS3's settings for this game (YAML)
	std::vector<Patch> patches;
	bool only_players = false;                        // devices that aren't in players are nobody's
	bool windowed = false;
	bool progress = false;
};

// Tells what went wrong as JSON and ends the program, from any thread. The code never changes: Pogue goes by it.
[[noreturn]] void fail(std::string_view code, std::string_view message);
// Ends the program at once: what RPCS3 has in memory needs no tidying, and tidying it can crash
[[noreturn]] void leave(int status);
// A line or more for whoever started the program
void say(std::string_view text);
std::string in_quotes(std::string_view text); // for JSON; bytes that aren't UTF-8 become U+FFFD

// ~/.local/share/pogue/runnerdata/ps3-pogue, or PS3_POGUE_DATA, without a slash at the end
const std::string& data_folder();
// Where say() writes. RPCS3 prints things of its own, and those go nowhere (early.cpp)
int out_file();
// RPCS3 has seen our folders by now in place of ~/.config and ~/.cache. Other libraries should see the player's own
void restore_environment();
// Makes sure of our folder, and that no other program uses it: a second one ends with "already-running"
void lock_data();
// Takes away files that weren't whole when the program ended (own.cpp)
void clear_unfinished();
// The same, and starts RPCS3's log there
void open_data();
// Does something with a file nobody has checked in a process of its own, with a limit to memory and time, and gives what it
// answers. It may write files if it says so. False if it crashed or took too long. Not after open_data(): the log has a thread
bool in_child(const std::function<std::string()>& work, std::string& answer, bool writes = false);
// Everything RPCS3 asks of its interface, for when there is no window
void without_window();
// Lets RPCS3's core start, with settings of ours
void start_core();
// The firmware that is installed, such as "4.93"; empty without
std::string firmware_version();

int command_info(const std::string& path, const std::string& icons);
int command_firmware(const std::string& path, bool progress);
int command_install(const std::string& path, bool progress);
int command_patches(const std::string& path, bool all);
int command_controllers();
int command_settings(bool all);
int command_launch(Options options);
