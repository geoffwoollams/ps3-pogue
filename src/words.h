#pragma once

#include <string>

enum class localized_string_id;

// In the menu's language: what is shown until the game starts, unless the launcher gave a text
std::string wait_text();
// A text of the console's windows, such as those of trophies and of a game's list of saves, with %0 for its value: in the menu's
// language, or in English where these windows' fonts lack its letters. Empty for one that isn't here
std::string window_text(localized_string_id id);
