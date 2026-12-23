#pragma once

#include "common.h"

struct Card
{
	std::string name;
	bool discrete = false;
	u64 memory = 0; // its own, in bytes
};

// The graphics cards Vulkan can use, the fastest first. Empty without Vulkan
std::vector<Card> graphics_cards();

// What RPCS3 is told, as its config.yml, from our settings, RPCS3's recommendations and core.*. Ends the program on a wrong one
std::string core_settings(const Options& options, const std::vector<Card>& cards, int display_height);
// One of our settings: what was asked for, or its default
std::string setting(const Options& options, std::string_view name);
