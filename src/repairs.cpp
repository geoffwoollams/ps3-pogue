// Repairs to mistakes in games that the console's timing hides and a busy computer's doesn't. Each is found by the code itself.
#include "stdafx.h"
#include "core/repairs.h"

LOG_CHANNEL(repair_log, "Repairs");

namespace
{
	u32 word(const u8* at)
	{
		return read_from_ptr_unsafe<be_t<u32>>(at);
	}

	// Call of Duty 4: the physics lists.
	//
	// The game has several physics worlds. For each it writes lists of bodies and joints and gives the SPUs a job for every group
	// in them, and it writes every world's lists to the same place, from the start. It waits for the jobs only when the lists are
	// full (512 bodies). An SPU that is late reads the next world's lists: numbers of bodies that its group doesn't have, with
	// which it writes over its own program. The game then hangs or crashes.
	//
	// With 512 instead of 0 as the first position in a world's lists, they count as full, so the game waits and starts from 0.
	constexpr u32 lists_size = 0x370;

	bool is_physics_lists(const u8* at)
	{
		return word(at) == 0x3ae00000 && word(at + 8) == 0x3b000000 && word(at + 0xc) == 0x3be10070 // position = 0, joints = 0
			&& word(at + 0x240) == 0x7c05ba14 && word(at + 0x244) == 0x2b800200                       // position + bodies > 512:
			&& word(at + 0x364) == 0x38600008 && word(at + 0x368) == 0x3ae00000                       // position = 0, and wait
			&& (word(at + 0x36c) & 0xfc000003) == 0x48000001;                                         // for jobs of kind 8
	}
}

void repair_program(u8* program, u32 size, u32 address, std::vector<u32>& changed)
{
	for (u32 i = 0; size >= lists_size && i <= size - lists_size; i += 4)
	{
		if (is_physics_lists(program + i))
		{
			write_to_ptr_unsafe<be_t<u32>>(program + i, 0x3ae00200);
			changed.push_back(address + i);
			repair_log.success("The physics lists at 0x%x wait for the jobs before", address + i);
		}
	}
}
