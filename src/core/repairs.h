// Repairs to games' own mistakes (repairs.cpp), for RPCS3's loader
#pragma once

#include "util/types.hpp"

#include <vector>

// Looks through a program that was loaded at the address, before it is compiled. The addresses of what was changed are added
void repair_program(u8* program, u32 size, u32 address, std::vector<u32>& changed);
