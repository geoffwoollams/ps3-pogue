// The machine code of SPU programs, kept from start to start: without it, all of a game's are compiled again each time.
//
// The file starts with what the code depends on (Head): this very build, the processor and the settings. If that differs, it starts
// afresh. Then come the programs (Entry), each with a checksum, in the order in which they were compiled. An end that is cut off is
// taken away, and a damaged program is compiled and added again.
//
// The program is at another address each time it starts. The code reaches everything outside it by name, so for each name the file has
// where it is from the program's beginning, or which of the few things it is that are made at every start. Code with a name that is
// neither isn't kept.
#include "stdafx.h"
#include "core/spu_code.h"

#include "Crypto/sha1.h"
#include "Emu/Cell/SPURecompiler.h"
#include "Emu/system_config.h"
#include "Utilities/JIT.h"
#include "Utilities/mutex.h"
#include "util/asm.hpp"
#include "util/sysinfo.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <map>
#include <mutex>
#include <fcntl.h>
#include <link.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <zstd.h>

LOG_CHANNEL(code_log, "SPUCode");

namespace
{
	using Sum = std::array<u8, 20>;

	struct Head
	{
		char magic[12];
		Sum made_for;
	};

	struct Entry
	{
		u32 magic;
		u32 packed;
		u32 size;
		u32 reserved;
		u64 clock; // 0 if it isn't part of the code
		Sum program;
		Sum sum; // Of all that is before it, and the packed bytes
		// Then the packed bytes
	};

	static_assert(sizeof(Head) == 32 && sizeof(Entry) == 64);

	constexpr char head_magic[12] = "SPU code 1\n";
	constexpr u32 entry_magic = 0x45555053;
	constexpr u32 most = 1u << 30; // No program comes near

	enum class Kind : u8
	{
		program, // The value is the distance from the beginning
		branch,
		escape,
		dispatch,
		all,
		segment,
	};

	struct Place
	{
		u64 at;
		Entry entry;
	};

	shared_mutex mutex;
	int file = -1;
	bool writable = false;
	u64 end = 0;
	u64 space = 0;
	Sum made_for{};
	std::map<Sum, Place> places;

	class Hash
	{
		sha1_context context;

	public:
		Hash()
		{
			sha1_starts(&context);
		}

		Hash& operator()(const void* data, usz size)
		{
			sha1_update(&context, static_cast<const u8*>(data), size);
			return *this;
		}

		Hash& operator()(const std::string& text)
		{
			const u64 size = text.size();
			return (*this)(&size, sizeof(size))(text.data(), size);
		}

		Sum get()
		{
			Sum sum;
			sha1_finish(&context, sum.data());
			return sum;
		}
	};

	struct Image
	{
		u64 base = 0, first = umax, last = 0;
		std::string build;
	};

	// This program in memory. The linker gives each build a number of its own
	const Image& image()
	{
		static const Image result = []
		{
			Image image;
			dl_iterate_phdr([](dl_phdr_info* info, size_t, void* out)
			{
				Image& image = *static_cast<Image*>(out);
				image.base = info->dlpi_addr;
				for (int i = 0; i < info->dlpi_phnum; i++)
				{
					const auto& part = info->dlpi_phdr[i];
					const u64 at = info->dlpi_addr + part.p_vaddr;
					if (part.p_type == PT_LOAD)
					{
						image.first = std::min<u64>(image.first, at);
						image.last = std::max<u64>(image.last, at + part.p_memsz);
					}
					for (u64 pos = 0; part.p_type == PT_NOTE && pos + sizeof(ElfW(Nhdr)) <= part.p_memsz;)
					{
						ElfW(Nhdr) note;
						std::memcpy(&note, reinterpret_cast<const char*>(at + pos), sizeof(note));
						const char* name = reinterpret_cast<const char*>(at + pos + sizeof(note));
						const char* value = name + utils::align<u32>(note.n_namesz, 4);
						if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == 4 && !std::memcmp(name, "GNU", 4))
							image.build.assign(value, note.n_descsz);
						pos += sizeof(note) + utils::align<u32>(note.n_namesz, 4) + utils::align<u32>(note.n_descsz, 4);
					}
				}
				return 1; // The first is the program itself
			}, &image);
			return image;
		}();
		return result;
	}

	// Settings that aren't part of the code. Any other counts, so that a new one can't be forgotten
	bool is_elsewhere(const std::string& name)
	{
		static constexpr std::string_view names[] = {"PPU ", "Accurate PPU ", "Stub PPU Traps", "Save LLVM logs", "Max LLVM Compile Threads",
			"LLVM Precompilation", "Thread Scheduler Mode", "Preferred SPU Threads", "Max SPURS Threads", "SPU delay penalty", "SPU Wake-Up Delay",
			"SPU Reservation Busy Waiting", "SPU GETLLAR Busy Waiting", "Libraries Control", "Hook static functions", "Max CPU Preempt Count",
			"Allow RSX CPU Preemptions", "Sleep Timers Accuracy", "Usleep Time Addend", "Performance Report Threshold", "Enable Performance Report"};
		return std::any_of(std::begin(names), std::end(names), [&](std::string_view each) { return name.starts_with(each); });
	}

	// All that the code depends on besides the SPU program
	Sum depends_on()
	{
		std::string settings;
		for (const auto& node : g_cfg.core.get_nodes())
			if (!is_elsewhere(node->get_name()))
				settings += node->get_name() + '=' + node->to_string() + '\n';

		return Hash()(image().build)(jit_compiler::cpu(g_cfg.core.llvm_cpu.to_string()))(utils::get_cpu_brand())
			(settings)(g_cfg.savestate.compatible_mode.to_string())(g_cfg.video.strict_rendering_mode.to_string())
			(utils::get_tsc_freq() ? "clock" : "no clock").get();
	}

	Sum sum_of(const spu_program& program)
	{
		return Hash()(&program.entry_point, 4)(&program.lower_bound, 4)(program.data.data(), program.data.size() * 4).get();
	}

	Sum sum_of(const Entry& entry, const std::string& packed)
	{
		return Hash()(&entry, offsetof(Entry, sum))(packed.data(), packed.size()).get();
	}

	bool read(int from, u64 at, void* to, usz size)
	{
		for (usz done = 0; done < size;)
		{
			const ssize_t count = ::pread(from, static_cast<char*>(to) + done, size - done, at + done);
			if (count < 0 && errno == EINTR)
				continue;
			if (count <= 0)
				return false;
			done += count;
		}
		return true;
	}

	bool write(int to, u64 at, const void* from, usz size)
	{
		for (usz done = 0; done < size;)
		{
			const ssize_t count = ::pwrite(to, static_cast<const char*>(from) + done, size - done, at + done);
			if (count < 0 && errno == EINTR)
				continue;
			if (count <= 0)
				return false;
			done += count;
		}
		return true;
	}

	void close()
	{
		if (file >= 0)
			::close(file);
		file = -1;
		writable = false;
		end = 0;
		places.clear();
	}

	// Without what newer entries replaced
	void tidy(const std::string& path)
	{
		const std::string temp = path + ".new";
		const int to = ::open(temp.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
		if (to < 0)
			return;

		Head head;
		std::string data;
		std::map<Sum, Place> moved;
		u64 pos = sizeof(Head);
		bool ok = ::flock(to, LOCK_EX | LOCK_NB) == 0 && read(file, 0, &head, sizeof(head)) && write(to, 0, &head, sizeof(head));

		for (auto it = places.begin(); ok && it != places.end(); it++)
		{
			data.resize(sizeof(Entry) + it->second.entry.packed);
			ok = read(file, it->second.at, data.data(), data.size()) && write(to, pos, data.data(), data.size());
			moved[it->first] = {pos, it->second.entry};
			pos += data.size();
		}

		if (!ok || ::rename(temp.c_str(), path.c_str()) != 0)
		{
			::unlink(temp.c_str());
			::close(to);
			return;
		}

		::close(file);
		file = to;
		end = pos;
		places = std::move(moved);
	}

	void put(std::string& out, const void* data, usz size)
	{
		out.append(static_cast<const char*>(data), size);
	}

	void put(std::string& out, const std::string& text)
	{
		const u32 size = ::size32(text);
		put(out, &size, sizeof(size));
		out += text;
	}

	bool take(std::string_view& in, void* data, usz size)
	{
		if (in.size() < size)
			return false;
		std::memcpy(data, in.data(), size);
		in.remove_prefix(size);
		return true;
	}

	bool take(std::string_view& in, std::string& text)
	{
		u32 size;
		if (!take(in, &size, sizeof(size)) || in.size() < size)
			return false;
		text.assign(in.data(), size);
		in.remove_prefix(size);
		return true;
	}

	bool describe(const spu_code::symbol& symbol, Kind& kind, u64& value)
	{
		const auto is = [&](auto thing)
		{
			return symbol.address == reinterpret_cast<u64>(thing);
		};

		value = 0;
		if (!symbol.address)
			kind = Kind::branch;
		else if (symbol.address >= image().first && symbol.address < image().last)
			kind = Kind::program, value = symbol.address - image().base;
		else if (is(spu_runtime::g_escape))
			kind = Kind::escape;
		else if (is(spu_runtime::tr_dispatch))
			kind = Kind::dispatch;
		else if (is(spu_runtime::tr_all))
			kind = Kind::all;
		else if (is(jit_runtime::alloc(0, 0)))
			kind = Kind::segment;
		else
			return false;
		return true;
	}

	bool locate(Kind kind, u64 value, u64& address)
	{
		switch (kind)
		{
		case Kind::program: address = image().base + value; return address >= image().first && address < image().last;
		case Kind::branch: address = 0; return true;
		case Kind::escape: address = reinterpret_cast<u64>(spu_runtime::g_escape); return true;
		case Kind::dispatch: address = reinterpret_cast<u64>(spu_runtime::tr_dispatch); return true;
		case Kind::all: address = reinterpret_cast<u64>(spu_runtime::tr_all); return true;
		case Kind::segment: address = reinterpret_cast<u64>(jit_runtime::alloc(0, 0)); return true;
		}
		return false;
	}
}

void spu_code::open(const std::string& path)
{
	std::lock_guard lock(mutex);

	close();

	if (path.empty() || image().build.empty())
		return;

	struct stat info{}, there{};
	for (int i = 0; i < 5; i++)
	{
		close();
		file = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
		if (file < 0)
		{
			code_log.error("%s can't be opened (%s)", path, std::strerror(errno));
			return;
		}

		// Another copy of this program may be writing to it: then it is only read
		writable = ::flock(file, LOCK_EX | LOCK_NB) == 0;

		// (or have put a tidier one in its place just now)
		if (::fstat(file, &info) == 0 && ::stat(path.c_str(), &there) == 0 && info.st_ino == there.st_ino)
			break;
		writable = false;
	}

	made_for = depends_on();
	const u64 size = info.st_size;

	Head head{};
	if (size < sizeof(head) || !read(file, 0, &head, sizeof(head)) || std::memcmp(head.magic, head_magic, sizeof(head_magic)) || head.made_for != made_for)
	{
		std::memcpy(head.magic, head_magic, sizeof(head_magic));
		head.made_for = made_for;
		if (!writable || ::ftruncate(file, 0) != 0 || !write(file, 0, &head, sizeof(head)))
		{
			close();
			return;
		}
		if (size)
			code_log.notice("The file was for another build, processor or settings: starting afresh");
		end = sizeof(head);
	}
	else
	{
		u64 used = 0;
		for (end = sizeof(head); end + sizeof(Entry) <= size;)
		{
			Entry entry;
			if (!read(file, end, &entry, sizeof(entry)) || entry.magic != entry_magic || entry.packed > most || entry.size > most || entry.packed > size - end - sizeof(entry))
				break;
			auto [it, is_new] = places.try_emplace(entry.program);
			if (!is_new)
				used -= sizeof(entry) + it->second.entry.packed;
			it->second = {end, entry};
			used += sizeof(entry) + entry.packed;
			end += sizeof(entry) + entry.packed;
		}

		if (end != size && writable)
		{
			code_log.warning("The file's last %u bytes are damaged", size - end);
			if (::ftruncate(file, end) != 0)
				writable = false;
		}

		if (writable && end - used > used / 4 + 0x100000)
			tidy(path);
	}

	struct statvfs disk{};
	space = ::fstatvfs(file, &disk) == 0 ? u64{disk.f_bavail} * disk.f_frsize / 4 : 0;
	code_log.notice("%u programs in %s (%u bytes)", places.size(), path, end);
}

bool spu_code::is_current()
{
	reader_lock lock(mutex);
	return file >= 0 && depends_on() == made_for;
}

bool spu_code::find(const spu_program& program, compiled& out)
{
	reader_lock lock(mutex);

	if (places.empty())
		return false;

	const auto it = places.find(sum_of(program));
	if (it == places.end() || (it->second.entry.clock && it->second.entry.clock != utils::get_tsc_freq()))
		return false;

	const Place place = it->second;
	std::string packed(place.entry.packed, 0), data;
	bool ok = read(file, place.at + sizeof(Entry), packed.data(), packed.size()) && sum_of(place.entry, packed) == place.entry.sum;

	if (ok)
	{
		data.resize(place.entry.size);
		ok = ZSTD_decompress(data.data(), data.size(), packed.data(), packed.size()) == data.size();
	}

	std::string_view rest = data;
	u32 count = 0;
	ok = ok && take(rest, out.function) && take(rest, &count, sizeof(count));
	out.symbols.clear();

	for (u32 i = 0; ok && i < count; i++)
	{
		Kind kind;
		u64 value;
		symbol& symbol = out.symbols.emplace_back();
		ok = take(rest, &kind, sizeof(kind)) && take(rest, &value, sizeof(value)) && take(rest, symbol.name) && locate(kind, value, symbol.address);
	}

	if (ok)
	{
		out.object = rest;
		return true;
	}

	lock.upgrade();
	if (const auto again = places.find(place.entry.program); again != places.end() && again->second.at == place.at)
	{
		code_log.warning("A program at 0x%x is damaged", place.at);
		places.erase(again);
	}
	return false;
}

void spu_code::add(const spu_program& program, const compiled& in)
{
	if (!is_current())
		return;

	std::string data;
	const u32 count = ::size32(in.symbols);
	put(data, in.function);
	put(data, &count, sizeof(count));
	for (const auto& symbol : in.symbols)
	{
		Kind kind;
		u64 value;
		if (!describe(symbol, kind, value))
		{
			code_log.notice("%s isn't kept: %s is unknown", in.function, symbol.name);
			return;
		}
		put(data, &kind, sizeof(kind));
		put(data, &value, sizeof(value));
		put(data, symbol.name);
	}
	data += in.object;
	if (data.size() > most)
		return;

	std::string packed(ZSTD_compressBound(data.size()), 0);
	const usz size = ZSTD_compress(packed.data(), packed.size(), data.data(), data.size(), 3);
	if (ZSTD_isError(size) || size > most)
		return;
	packed.resize(size);

	Entry entry{};
	entry.magic = entry_magic;
	entry.packed = ::size32(packed);
	entry.size = ::size32(data);
	entry.clock = in.has_clock ? utils::get_tsc_freq() : 0;
	entry.program = sum_of(program);
	entry.sum = sum_of(entry, packed);
	packed.insert(0, reinterpret_cast<const char*>(&entry), sizeof(entry));

	std::lock_guard lock(mutex);

	if (!writable)
		return;

	if (packed.size() > space || !write(file, end, packed.data(), packed.size()))
	{
		code_log.error("No more programs are kept: the disk is full or can't be written to");
		if (::ftruncate(file, end) != 0)
			code_log.error("%s", std::strerror(errno));
		writable = false;
		return;
	}

	places[entry.program] = {end, entry};
	end += packed.size();
	space -= packed.size();
}
