// The machine code of SPU programs, kept from start to start (spu_code.cpp), for RPCS3's SPU recompiler
#pragma once

#include "util/types.hpp"

#include <string>
#include <vector>

struct spu_program;

namespace spu_code
{
	struct symbol
	{
		std::string name;
		u64 address; // 0: a branch that has to be made anew
	};

	struct compiled
	{
		std::string function;        // The name of the program's first function
		std::vector<symbol> symbols; // What the object needs from outside
		std::string object;          // As the compiler gave it
		bool has_clock = false;      // The speed of the processor's clock is part of the code
	};

	// The file for the game that starts, or none
	void open(const std::string& path);

	// Whether the settings are still those that the file is for (some can be changed while a game runs)
	bool is_current();

	bool find(const spu_program& program, compiled& out);
	void add(const spu_program& program, const compiled& in);
}
