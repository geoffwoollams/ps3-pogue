#pragma once

#include <string>
#include <vector>

struct Game
{
	std::string path;     // what launch and install take
	std::string kind;     // disc, image, package, installed, program
	std::string id;       // BCUS98296
	std::string name;
	std::string version;
	std::string update;   // the version that is started, if an installed update has another
	std::string category; // PARAM.SFO's: DG disc, HG hard disk game, GD update or extra content...
	std::string firmware; // the least it needs, such as 4.50
	std::string key;      // of an image: ok, missing or invalid
	std::string icon;     // PNG
	std::string boot;     // what RPCS3 starts; empty if it can't be started as it is
	std::vector<std::pair<std::string, std::string>> names; // by language
	std::vector<std::string> extras;                        // packages in the disc's own folders
};

// The games at a path, or in the folders below it. Reads files nobody has checked: only in a process of its own
std::vector<Game> find_games(const std::string& path);
// RPCS3's hashes of the game's programs, by which patches go ("PPU-" and 40 digits), a line each: until one that LIST has.
// "?" is one that can't be read. As above: only in a process of its own
std::string programs_of(const Game& game, const std::string& list);
// The same as find_games, from such a process. Ends the program if there is nothing, or if it fails
std::vector<Game> games_at(const std::string& path);

// A text out of a game's file as one line, whatever is in it
std::string plain_name(std::string_view text);
