#pragma once

#include "common.h"
#include "games.h"

// Leaves the chosen patches where RPCS3 finds them, and only those. What to say about them in the log. A patch that isn't
// there or can't be on keeps no game from starting: the list changes, and so does a game's version
std::vector<std::string> turn_on_patches(const std::vector<Patch>& chosen, const Game& game);
