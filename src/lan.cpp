// The console's network: other copies of this program, wherever they can be reached. Every socket a game opens comes through here.
//
// Each console has an address of its own, 10.x.y.z, made from what identifies it. Games see only these, so an address that a game
// writes into its packets means the same console to everybody, whatever network lies between them.
//
// Datagrams all go through one port of this program's, whatever ports the game uses, with a few bytes in front that say which
// (Kind::data). A stream is a TCP connection of its own that starts with who it is from (Opening).
//
// The others are found with greetings (Kind::hello): to the broadcast address of every interface that has one, and one by one to
// this computer's other copies, to Tailscale's devices, to the small networks of interfaces without broadcast, to the lan_peers
// setting, and to those the others know. An answer has to repeat the number that was in the greeting, which is another for every
// address, so an address counts only once something sent there has arrived. A game's broadcast is sent to every console that was
// found.
//
// That begins with the program, because games ask for the player's name early, and it has to be another than everybody else's
// (names.h). Strangers are looked for only a short while then, and again as soon as the game uses the network.
//
// Anything else a game sends or connects to goes there as it is, if it is on a network of this computer's. The internet is only
// reached with the internet setting, and only then names are looked up, by the server the system asks.
#include "stdafx.h"
#include "core/lan.h"
#include "names.h"

#include "Crypto/sha1.h"
#include "Utilities/File.h"
#include "Utilities/StrUtil.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

LOG_CHANNEL(lan_log, "LAN");

namespace
{
	constexpr u16 first_port = 47630; // and the seven after it, for more copies on one computer
	constexpr int copies = 8;
	constexpr u8 version = 1;
	constexpr usz most_peers = 64, most_streams = 32, most_told = 16, most_waiting = 512, most_candidates = 256;
	constexpr usz largest = 65000;
	constexpr s64 silence = 30'000; // ms after which a console is gone
	constexpr s64 first_look = 30'000; // ms for which others are looked for before the game uses the network
	constexpr u8 hello_mark[4] = {'P', 'S', '3', 'N'}, stream_mark[4] = {'P', 'S', '3', 'S'};

	// All numbers are little-endian, addresses four bytes in their usual order.
	//   mark[4] version kind sender[8]                                  every packet
	//   hello, answer: number[4] time[4] address[4] [streams consoles names]  what is in brackets only to a console that has answered before
	//     streams: count { the game's port[2] the system's[2] }   consoles: count { id[8] ip[4] port[2] }
	//     names: size { what names_say wrote }                         older copies don't send it, and don't look at it
	//   data: from port[2] to port[2] flags the game's data
	enum Kind : u8 { hello = 1, answer = 2, data = 3, bye = 4 };
	constexpr usz head_size = 14, opening_size = 34;
	constexpr u8 to_everyone = 1;

	struct End
	{
		u32 ip = 0;
		u16 port = 0;
		auto operator<=>(const End&) const = default;
	};

	struct Way
	{
		End end;
		s64 heard = 0;
		u32 delay = 0;
	};

	struct Peer
	{
		u32 address = 0, typed = 0; // what the game sees; what the game called it by, if that was its real address
		std::vector<Way> ways;
		usz best = 0;
		bool knows = false; // this console: what is sent before is ignored
		std::map<u16, u16> streams; // where the system listens for a port of the game's
	};

	struct Socket
	{
		bool datagram = false, reusable = false, loopback = false, any = true, listening = false, bound = false;
		u16 port = 0;
		End to{};                               // connected
		std::vector<u8> opening;                // of a stream, not sent yet
		bool other = false;                     // a stream to another console
		End asked{};                            // where it looks up names, as the game says
		int inner = -1, direct = -1;            // where its datagrams are put in; for addresses that aren't a console's
		std::deque<std::vector<u8>> waiting;    // what the system had no room for
	};

	// In front of a datagram on its way from inner to the game's end
	struct Envelope
	{
		u32 ip;
		u16 port;
		u8 addressed, reserved;
	};

	struct Recent
	{
		s64 time;
		std::vector<u8> packet;
	};

	bool s_on = false, s_lan = false, s_internet = false; // either of the two
	u64 s_id = 0;
	u32 s_address = 0;
	std::array<u8, 6> s_mac{};
	std::string s_wanted_peers;

	std::mutex s_mutex; // for everything below
	std::map<int, Socket> s_sockets;
	std::map<u64, Peer> s_peers;
	std::set<u32> s_own; // the addresses of this computer
	std::map<End, s64> s_told; // where others say that consoles are, and what the game calls by its real address
	std::deque<Recent> s_recent;
	std::condition_variable s_look;
	bool s_started = false, s_used = false, s_look_now = false;
	s64 s_began = 0;
	std::vector<u8> s_names; // as the others were told last
	int s_net = -1, s_wake = -1;
	std::array<u8, 16> s_secret{}; // for the numbers in greetings
	struct Net
	{
		u32 address, mask, everyone;
	};
	std::vector<Net> s_nets; // the networks that were greeted as a whole
	std::set<u32> s_named;   // the addresses of the lan_peers setting
	u16 s_next_port = 49152;

	atomic_t<s64> s_sent = 0, s_received = 0;

	s64 now()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() + 1;
	}

	bool is_loopback(u32 a) { return a >> 24 == 127; }
	bool is_multicast(u32 a) { return a >> 28 == 14; }
	bool is_console_net(u32 a) { return a >> 24 == 10; }
	bool is_everyone(u32 a) { return a == 0xffffffff || a == 0x0affffff || is_multicast(a); }

	// Not on a network of this computer's, whatever VPN that is. Some of them use addresses that are others' on the internet
	bool is_outside(u32 a)
	{
		if (!(a >> 24) || is_loopback(a) || is_console_net(a) || is_everyone(a) || a >> 20 == 0xac1 || a >> 16 == 0xc0a8 || a >> 16 == 0xa9fe || a >> 22 == 0x191)
			return false;
		// Read again after a second at the earliest: a game asks for every packet it sends
		static std::mutex mutex;
		static std::vector<std::pair<u32, u32>> nets;
		static s64 read_at = 0;
		std::lock_guard lock(mutex);
		if (const s64 time = now(); !read_at || time - read_at > 1000)
		{
			read_at = time;
			nets.clear();
			if (const fs::file file{"/proc/net/route"})
			{
				for (const std::string& line : fmt::split(file.to_string(), {"\n"}))
				{
					u32 to = 0, mask = 0;
					// (a way for half the internet is that of a VPN that everything goes through)
					if (std::sscanf(line.c_str(), "%*s %x %*x %*x %*d %*d %*d %x", &to, &mask) == 2 && ntohl(mask) >= 0xff000000)
						nets.emplace_back(ntohl(to), ntohl(mask));
				}
			}
		}
		return std::none_of(nets.begin(), nets.end(), [&](const auto& net) { return (a & net.second) == net.first; });
	}

	std::string text(u32 a) { return fmt::format("%u.%u.%u.%u", a >> 24, a >> 16 & 255, a >> 8 & 255, a & 255); }

	int failed(int error)
	{
		errno = error;
		return -1;
	}

	sockaddr_in native(const End& end)
	{
		sockaddr_in out{};
		out.sin_family = AF_INET;
		out.sin_port = htons(end.port);
		out.sin_addr.s_addr = htonl(end.ip);
		return out;
	}

	End end_of(const sockaddr_in& a)
	{
		return {ntohl(a.sin_addr.s_addr), ntohs(a.sin_port)};
	}

	void give(sockaddr_storage& out, const End& end)
	{
		out = {};
		reinterpret_cast<sockaddr_in&>(out) = native(end);
	}

	// The server that looks up names for this computer, or else the one the game asks
	End name_server(const End& asked)
	{
		// As the routes above
		static std::mutex mutex;
		static u32 server = 0;
		static s64 read_at = 0;
		std::lock_guard lock(mutex);
		if (const s64 time = now(); !read_at || time - read_at > 1000)
		{
			read_at = time;
			server = 0;
			if (const fs::file file{"/etc/resolv.conf"})
			{
				for (const std::string& line : fmt::split(file.to_string(), {"\n"}))
				{
					char word[64]{};
					in_addr a{};
					if (std::sscanf(line.c_str(), " nameserver %63s", word) == 1 && ::inet_pton(AF_INET, word, &a) == 1)
					{
						server = ntohl(a.s_addr);
						break;
					}
				}
			}
		}
		return server ? End{server, asked.port} : asked;
	}

	// ---- packets

	template <typename T>
	void put(std::vector<u8>& out, T value)
	{
		for (usz i = 0; i < sizeof(T); i++)
			out.push_back(static_cast<u8>(static_cast<u64>(value) >> (8 * i)));
	}

	void put_ip(std::vector<u8>& out, u32 ip)
	{
		for (int i = 24; i >= 0; i -= 8)
			out.push_back(static_cast<u8>(ip >> i));
	}

	// Reads as long as there is something. After the end everything is 0 and good is false
	struct Reader
	{
		const u8* at;
		const u8* end;
		bool good = true;

		bool has(usz n)
		{
			return good = good && static_cast<usz>(end - at) >= n;
		}

		template <typename T>
		T get()
		{
			if (!has(sizeof(T)))
				return 0;
			u64 value = 0;
			for (usz i = 0; i < sizeof(T); i++)
				value |= u64{*at++} << (8 * i);
			return static_cast<T>(value);
		}

		u32 ip()
		{
			if (!has(4))
				return 0;
			at += 4;
			return u32{at[-4]} << 24 | u32{at[-3]} << 16 | u32{at[-2]} << 8 | at[-1];
		}
	};

	std::vector<u8> packet(Kind kind)
	{
		std::vector<u8> out(hello_mark, hello_mark + 4);
		out.push_back(version);
		out.push_back(kind);
		put(out, s_id);
		return out;
	}

	void send_to(const End& end, const std::vector<u8>& what)
	{
		const sockaddr_in to = native(end);
		// It may be lost, as on any network
		::sendto(s_net, what.data(), what.size(), MSG_DONTWAIT | MSG_NOSIGNAL, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
	}

	const Way& way(Peer& peer)
	{
		// The quickest that works. It is only changed for one that is much better
		const s64 time = now();
		const auto works = [&](const Way& w) { return time - w.heard < 12'000; };
		if (peer.best >= peer.ways.size())
			peer.best = 0;
		for (usz i = 0; i < peer.ways.size(); i++)
		{
			const Way &a = peer.ways[i], &b = peer.ways[peer.best];
			if (works(a) && (!works(b) || a.delay * 2 + 2 < b.delay))
				peer.best = i;
		}
		return peer.ways[peer.best];
	}

	std::vector<u8> own_names()
	{
		std::vector<u8> out(NAMES_MESSAGE);
		out.resize(names_say(out.data()));
		return out;
	}

	void tell_more(std::vector<u8>& out, u64 to)
	{
		std::vector<std::pair<u16, u16>> streams;
		for (const auto& [fd, socket] : s_sockets)
		{
			sockaddr_in local{};
			socklen_t size = sizeof(local);
			if (!socket.datagram && socket.listening && streams.size() < most_streams && ::getsockname(fd, reinterpret_cast<sockaddr*>(&local), &size) == 0)
				streams.emplace_back(socket.port, ntohs(local.sin_port));
		}
		put(out, static_cast<u8>(streams.size()));
		for (const auto& [game, system] : streams)
		{
			put(out, game);
			put(out, system);
		}
		std::vector<u8> others;
		u8 count = 0;
		for (auto& [id, peer] : s_peers)
		{
			for (const Way& w : peer.ways)
			{
				if (id == to || count >= most_told)
					break;
				put(others, id);
				put_ip(others, w.end.ip);
				put(others, w.end.port);
				count++;
			}
		}
		put(out, count);
		out.insert(out.end(), others.begin(), others.end());
		const std::vector<u8> names = own_names();
		put(out, static_cast<u8>(names.size()));
		out.insert(out.end(), names.begin(), names.end());
	}

	std::vector<u8> greeting(Kind kind, u32 number, u32 time, u64 to)
	{
		std::vector<u8> out = packet(kind);
		put(out, number);
		put(out, time);
		put_ip(out, s_address);
		if (to)
			tell_more(out, to);
		return out;
	}

	// The number for greetings to an address. Nobody else can work out another address's
	u32 number_for(u32 ip)
	{
		u8 in[sizeof(s_secret) + 4], out[20];
		std::memcpy(in, s_secret.data(), sizeof(s_secret));
		std::memcpy(in + sizeof(s_secret), &ip, 4);
		sha1(in, sizeof(in), out);
		u32 number;
		std::memcpy(&number, out, 4);
		return number;
	}

	// Whether an answer from there repeats what was sent there, or to everybody on a network it is on
	bool number_fits(u32 number, u32 ip)
	{
		return number == number_for(ip) || std::any_of(s_nets.begin(), s_nets.end(), [&](const Net& net)
		{
			return (ip & net.mask) == (net.address & net.mask) && number == number_for(net.everyone);
		});
	}

	// Whether anything from there is listened to
	bool is_heard(u32 ip)
	{
		return !is_outside(ip) ? s_lan : s_internet || s_named.contains(ip);
	}

	void greet(const End& end, u64 to = 0)
	{
		send_to(end, greeting(hello, number_for(end.ip), static_cast<u32>(now()), to));
	}

	void greet_peers()
	{
		for (auto& [id, peer] : s_peers)
			for (const Way& w : peer.ways)
				greet(w.end, id);
	}

	// At once when the player's name isn't the same any more, or the game knows it now
	void tell_names()
	{
		if (std::vector<u8> names = own_names(); names != s_names)
		{
			s_names = std::move(names);
			greet_peers();
		}
	}

	// ---- to the game

	void put_in(Socket& socket, const End& from, bool addressed, const u8* what, usz size)
	{
		if (socket.to.port && !is_everyone(socket.to.ip) && socket.to != from)
			return;
		const Envelope envelope{from.ip, from.port, addressed, 0};
		std::vector<u8> all(sizeof(envelope) + size);
		std::memcpy(all.data(), &envelope, sizeof(envelope));
		if (size)
			std::memcpy(all.data() + sizeof(envelope), what, size);
		if (!socket.waiting.empty() || ::send(socket.inner, all.data(), all.size(), MSG_DONTWAIT | MSG_NOSIGNAL) < 0)
		{
			if (socket.waiting.size() < most_waiting)
				socket.waiting.push_back(std::move(all));
		}
	}

	void hand_out(u16 port, const End& from, bool addressed, const u8* what, usz size)
	{
		Socket* last = nullptr;
		for (auto& [fd, socket] : s_sockets)
		{
			if (!socket.datagram || socket.port != port || (socket.loopback && !is_loopback(from.ip)))
				continue;
			if (!addressed)
				put_in(socket, from, false, what, size);
			last = &socket;
		}
		if (addressed && last)
			put_in(*last, from, true, what, size);
	}

	// ---- from the others

	bool on_this_computer(u32 ip)
	{
		return is_loopback(ip) || s_own.contains(ip);
	}

	bool knows_other_computers()
	{
		return std::any_of(s_peers.begin(), s_peers.end(), [](const auto& p) { return std::any_of(p.second.ways.begin(), p.second.ways.end(), [](const Way& w) { return !on_this_computer(w.end.ip); }); });
	}

	void heard_from(u64 id, u32 address, const End& end, u32 delay)
	{
		const bool known = s_peers.contains(id);
		if (!known && s_peers.size() >= most_peers)
			return;
		Peer& peer = s_peers[id];
		if (!known)
		{
			// Two of the same are as good as impossible. The second then can't be reached by what the game says about itself
			const auto taken = [&](u32 a) { return a == s_address || std::any_of(s_peers.begin(), s_peers.end(), [&](const auto& p) { return p.first != id && p.second.address == a; }); };
			if (!is_console_net(address))
				address = 0x0a000001 + (address * 31 + 7) % 0xfffffd;
			// There are fewer consoles than addresses, so this ends
			while (taken(address) || is_everyone(address))
				address = address >= 0x0afffffe ? 0x0a000001 : address + 1;
			peer.address = address;
			lan_log.notice("Another console: %s, at %s:%d, %d ms", text(peer.address), text(end.ip), end.port, delay);
		}
		auto found = std::find_if(peer.ways.begin(), peer.ways.end(), [&](const Way& w) { return w.end == end; });
		if (found == peer.ways.end())
		{
			if (peer.ways.size() >= 6)
				peer.ways.erase(std::min_element(peer.ways.begin(), peer.ways.end(), [](const Way& a, const Way& b) { return a.heard < b.heard; }));
			if (known)
				lan_log.notice("%s is at %s:%d too, %d ms", text(peer.address), text(end.ip), end.port, delay);
			found = peer.ways.insert(peer.ways.end(), Way{end, 0, delay});
		}
		found->heard = now();
		found->delay = delay;
		if (known)
			return;
		greet(end, id);
		// There may be more on that computer
		if (!on_this_computer(end.ip))
			for (int i = 0; i < copies; i++)
				if (const End other{end.ip, static_cast<u16>(first_port + i)}; other != end && s_told.size() < most_candidates && s_told.emplace(other, now()).second)
					greet(other);
		s_look.notify_all();
	}

	Way* known_way(u64 id, const End& end)
	{
		const auto peer = s_peers.find(id);
		if (peer == s_peers.end())
			return nullptr;
		const auto found = std::find_if(peer->second.ways.begin(), peer->second.ways.end(), [&](const Way& w) { return w.end == end; });
		return found == peer->second.ways.end() ? nullptr : &*found;
	}

	void more_told(Reader& in, u64 id, const End& end)
	{
		// Only who knows this console says more. What the game has just asked everybody was before that
		if (!std::exchange(s_peers[id].knows, true))
			for (const Recent& each : s_recent)
				if (now() - each.time < 3000)
					send_to(end, each.packet);
		std::map<u16, u16> streams;
		for (u8 count = in.get<u8>(); in.good && count; count--)
		{
			const u16 game = in.get<u16>(), system = in.get<u16>();
			if (in.good && game && system && streams.size() < most_streams)
				streams[game] = system;
		}
		if (!in.good)
			return;
		s_peers[id].streams = std::move(streams);
		usz taken = 0;
		for (u8 count = in.get<u8>(); in.good && count; count--)
		{
			const u64 other = in.get<u64>();
			End at{in.ip(), in.get<u16>()};
			// On the same computer as the one that says so
			if (is_loopback(at.ip))
				at.ip = end.ip;
			// No more than a console says, and nowhere that wouldn't be listened to
			if (!in.good || other == s_id || !at.ip || !at.port || is_everyone(at.ip) || known_way(other, at) || taken >= most_told || !is_heard(at.ip))
				continue;
			taken++;
			if (s_told.size() < most_candidates && s_told.emplace(at, now()).second)
				greet(at);
		}
		if (!in.good || in.at == in.end)
			return;
		if (const u8 size = in.get<u8>(); in.has(size))
		{
			names_hear(id, in.at, size);
			tell_names();
		}
	}

	void received(const u8* what, usz size, const End& from)
	{
		Reader in{what, what + size};
		if (!s_lan || !in.has(head_size) || std::memcmp(what, hello_mark, 4) != 0 || !is_heard(from.ip))
			return;
		if (what[4] != version)
		{
			static bool told = false;
			if (!std::exchange(told, true))
				lan_log.warning("%s has another version of this program (%d): it can't be played with", text(from.ip), what[4]);
			return;
		}
		const u8 kind = what[5];
		in.at += 6;
		const u64 id = in.get<u64>();
		if (!id || id == s_id)
			return;
		Way* const known = known_way(id, from);

		if (kind == data)
		{
			const u16 from_port = in.get<u16>(), to_port = in.get<u16>();
			const u8 flags = in.get<u8>();
			if (!in.good || !from_port || !to_port)
				return;
			if (!known)
			{
				// It knows this console, but this one was started again or it has moved
				greet(from);
				return;
			}
			known->heard = now();
			const Peer& peer = s_peers[id];
			hand_out(to_port, {peer.typed ? peer.typed : peer.address, from_port}, !(flags & to_everyone), in.at, in.end - in.at);
		}
		else if (kind == hello)
		{
			const u32 number = in.get<u32>(), time = in.get<u32>();
			in.ip();
			if (!in.good)
				return;
			send_to(from, greeting(answer, number, time, known ? id : 0));
			if (!known)
			{
				greet(from);
				return;
			}
			if (in.at != in.end)
				more_told(in, id, from);
		}
		else if (kind == answer)
		{
			const u32 number = in.get<u32>(), time = in.get<u32>();
			const u32 address = in.ip();
			if (!in.good || !number_fits(number, from.ip))
				return;
			heard_from(id, address, from, std::min<u32>(static_cast<u32>(now()) - time, 60'000));
			if (in.at != in.end && known_way(id, from))
				more_told(in, id, from);
		}
		else if (kind == bye && known)
		{
			lan_log.notice("%s has left", text(s_peers[id].address));
			s_peers.erase(id);
		}
	}

	// ---- streams

	int state(int fd)
	{
		tcp_info info{};
		socklen_t size = sizeof(info);
		return ::getsockopt(fd, IPPROTO_TCP, TCP_INFO, &info, &size) == 0 ? info.tcpi_state : TCP_CLOSE;
	}

	bool is_established(int fd)
	{
		const int is = state(fd);
		return is != TCP_SYN_SENT && is != TCP_CLOSE;
	}

	// Says who this is, before the game's own data
	void open_stream(int fd, Socket& socket)
	{
		if (!socket.opening.empty() && is_established(fd) && ::send(fd, socket.opening.data(), socket.opening.size(), MSG_DONTWAIT | MSG_NOSIGNAL) == static_cast<ssize_t>(socket.opening.size()))
			socket.opening.clear();
	}

	// ---- the threads

	[[noreturn]] void receive_loop()
	{
		std::vector<u8> room(65536);
		std::vector<pollfd> all;
		while (true)
		{
			all.assign({{s_net, POLLIN, 0}, {s_wake, POLLIN, 0}});
			{
				std::lock_guard lock(s_mutex);
				for (const auto& [fd, socket] : s_sockets)
				{
					if (socket.direct >= 0)
						all.push_back({socket.direct, POLLIN, 0});
					// One that failed or was shut down is ready each time it is asked about, for as long as the game keeps it
					if (const int is = socket.opening.empty() ? TCP_CLOSE : state(fd); is == TCP_SYN_SENT || is == TCP_ESTABLISHED || is == TCP_CLOSE_WAIT)
						all.push_back({fd, POLLOUT, 0});
				}
			}
			if (::poll(all.data(), all.size(), 1000) < 0 && errno != EINTR)
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			if (all[1].revents)
			{
				u64 count;
				if (::read(s_wake, &count, sizeof(count)) < 0)
					continue;
			}
			std::lock_guard lock(s_mutex);
			sockaddr_in from{};
			for (int i = 0; i < 256; i++)
			{
				socklen_t size = sizeof(from);
				const ssize_t got = ::recvfrom(s_net, room.data(), room.size(), MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&from), &size);
				if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
					break;
				if (got > 0)
					received(room.data(), got, end_of(from));
			}
			for (usz i = 2; i < all.size(); i++)
			{
				if (!all[i].revents)
					continue;
				for (auto& [fd, socket] : s_sockets)
				{
					if (fd == all[i].fd && !socket.opening.empty())
						open_stream(fd, socket);
					if (socket.direct != all[i].fd)
						continue;
					for (int n = 0; n < 64; n++)
					{
						socklen_t size = sizeof(from);
						const ssize_t got = ::recvfrom(socket.direct, room.data(), room.size(), MSG_DONTWAIT, reinterpret_cast<sockaddr*>(&from), &size);
						if (got < 0)
							break;
						// The game waits for an answer from where it asked
						const End end = end_of(from);
						const bool answer = socket.asked.port && end.port == socket.asked.port && end == name_server(socket.asked);
						// Only from where the game could send to
						if (answer || (is_outside(end.ip) ? s_internet : s_lan))
							put_in(socket, answer ? socket.asked : end, true, room.data(), got);
					}
				}
			}
		}
	}

	// The addresses of Tailscale's devices that are there, from its service on this computer
	std::vector<u32> tailscale()
	{
		std::vector<u32> found;
		const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd < 0)
			return found;
		sockaddr_un name{};
		name.sun_family = AF_UNIX;
		std::strcpy(name.sun_path, "/var/run/tailscale/tailscaled.sock");
		const timeval wait{2, 0};
		::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
		::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
		const std::string_view ask = "GET /localapi/v0/status HTTP/1.0\r\nHost: local-tailscaled.sock\r\n\r\n";
		std::string all;
		if (::connect(fd, reinterpret_cast<const sockaddr*>(&name), sizeof(name)) == 0 && ::send(fd, ask.data(), ask.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(ask.size()))
		{
			char part[16384];
			for (ssize_t got; all.size() < 8 << 20 && (got = ::recv(fd, part, sizeof(part), 0)) > 0;)
				all.append(part, got);
		}
		::close(fd);

		// What is wanted of the JSON: "Peer": {KEY: {"TailscaleIPs": ["100.x.y.z", ...], "Online": true, ...}, ...}. Strings are kept
		// apart from the rest, so that nothing in a name can look like either
		int depth = 0, peers = -1;
		std::string last, key;
		u32 ip = 0;
		bool online = false, in_list = false;
		for (usz i = all.find("\r\n\r\n") == umax ? all.size() : all.find("\r\n\r\n") + 4; i < all.size(); i++)
		{
			const char c = all[i];
			if (c == '"')
			{
				last.clear();
				for (i++; i < all.size() && all[i] != '"'; i++)
				{
					if (all[i] == '\\')
						i++;
					else
						last += all[i];
				}
				in_addr a{};
				if (in_list && key == "TailscaleIPs" && !ip && ::inet_pton(AF_INET, last.c_str(), &a) == 1)
					ip = ntohl(a.s_addr);
			}
			else if (c == ':')
				key = last;
			else if (c == '{')
			{
				if (++depth == 2 && key == "Peer")
					peers = 2;
				if (peers == 2 && depth == 3)
					ip = 0, online = false;
			}
			else if (c == '}')
			{
				if (peers == 2 && depth == 3 && ip && online)
					found.push_back(ip);
				if (--depth < peers)
					peers = -1;
			}
			else if (c == '[')
				in_list = peers == 2 && depth == 3;
			else if (c == ']')
				in_list = false;
			else if (c == 't' && peers == 2 && depth == 3 && key == "Online" && all.compare(i, 4, "true") == 0)
				online = true;
		}
		return found;
	}

	// A test can name the only interface to use
	const char* only_interface()
	{
		const char* name = std::getenv("PS3_POGUE_LAN_INTERFACE");
		return name && *name ? name : nullptr;
	}

	void keep_to_interface(int fd)
	{
		if (const char* name = only_interface(); name && ::setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, name, static_cast<socklen_t>(std::strlen(name))) != 0)
			lan_log.error("Not only %s is used: error %d", name, errno);
	}

	void broadcast(int index, u32 address, const std::vector<u8>& what)
	{
		for (int i = 0; i < copies; i++)
		{
			sockaddr_in to = native({address, static_cast<u16>(first_port + i)});
			iovec part{const_cast<u8*>(what.data()), what.size()};
			alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in_pktinfo))]{};
			msghdr message{};
			message.msg_name = &to;
			message.msg_namelen = sizeof(to);
			message.msg_iov = &part;
			message.msg_iovlen = 1;
			message.msg_control = control;
			message.msg_controllen = sizeof(control);
			cmsghdr* head = CMSG_FIRSTHDR(&message);
			head->cmsg_level = IPPROTO_IP;
			head->cmsg_type = IP_PKTINFO;
			head->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
			in_pktinfo info{};
			info.ipi_ifindex = index;
			std::memcpy(CMSG_DATA(head), &info, sizeof(info));
			::sendmsg(s_net, &message, MSG_DONTWAIT | MSG_NOSIGNAL);
		}
	}

	[[noreturn]] void look_loop()
	{
		std::vector<End> named;
		std::vector<u32> devices;
		std::deque<End> sweep;
		s64 next_round = 0, next_strangers = 0, next_names = 0, next_devices = 0, next_sweep = 0;
		u32 round = 0, sweeps = 0;
		std::unique_lock lock(s_mutex);
		while (true)
		{
			s_look.wait_for(lock, std::chrono::milliseconds(sweep.empty() ? 500 : 50), [] { return s_look_now; });
			const bool hurry = std::exchange(s_look_now, false);
			const s64 time = now();
			names_playing(lan::in_match());
			tell_names();

			std::erase_if(s_peers, [&](auto& each)
			{
				std::erase_if(each.second.ways, [&](const Way& w) { return time - w.heard > silence; });
				if (each.second.ways.empty())
					lan_log.notice("%s isn't heard any more", text(each.second.address));
				return each.second.ways.empty();
			});
			while (!s_recent.empty() && time - s_recent.front().time > 3000)
				s_recent.pop_front();
			// The copies beside this one are no reason to look less for other computers
			const bool alone = !knows_other_computers();

			// Not all at once: some networks lose a burst
			for (int i = 0; i < 32 && !sweep.empty(); i++)
			{
				greet(sweep.front());
				sweep.pop_front();
			}
			if (time < next_round && !hurry)
				continue;
			next_round = time + (alone ? 2000 : 5000);
			greet_peers();
			// Others are looked for seldom when there is somebody: who comes later looks often
			if (!alone && time < next_strangers && !hurry)
				continue;
			if (!s_used && time - s_began > first_look)
				continue;
			next_strangers = time + 15'000;
			const bool all_ports = round++ % 3 == 0 || !alone;

			std::erase_if(s_told, [&](const auto& each) { return time - each.second > 60'000; });
			for (const auto& [end, since] : s_told)
				greet(end);
			std::vector<std::pair<int, Net>> loud;

			// What can take a while, without the lock
			lock.unlock();
			if (time >= next_names && !s_wanted_peers.empty())
			{
				named.clear();
				for (const std::string& each : fmt::split(s_wanted_peers, {",", " "}))
				{
					const usz colon = each.rfind(':');
					addrinfo hints{}, *list = nullptr;
					hints.ai_family = AF_INET;
					hints.ai_socktype = SOCK_DGRAM;
					const int port = colon == umax ? 0 : std::atoi(each.c_str() + colon + 1);
					if (::getaddrinfo(each.substr(0, colon).c_str(), nullptr, &hints, &list) == 0 && list)
					{
						const u32 ip = end_of(*reinterpret_cast<const sockaddr_in*>(list->ai_addr)).ip;
						for (int i = 0; i < (port > 0 && port < 65536 ? 1 : copies); i++)
							named.push_back({ip, static_cast<u16>(port > 0 && port < 65536 ? port : first_port + i)});
						::freeaddrinfo(list);
					}
				}
				next_names = time + 60'000;
			}
			if (time >= next_devices)
			{
				devices = tailscale();
				next_devices = time + (devices.empty() ? 30'000 : 15'000);
			}
			std::vector<std::pair<u32, u32>> small; // first and last address
			std::set<u32> own;
			std::set<std::string> quiet;            // interfaces that can't broadcast
			ifaddrs* interfaces = nullptr;
			if (::getifaddrs(&interfaces) != 0)
				interfaces = nullptr;
			for (const ifaddrs* each = interfaces; each; each = each->ifa_next)
			{
				if (each->ifa_addr && each->ifa_addr->sa_family == AF_INET)
					own.insert(end_of(*reinterpret_cast<const sockaddr_in*>(each->ifa_addr)).ip);
				if (!each->ifa_addr || !each->ifa_netmask || each->ifa_addr->sa_family != AF_INET || !(each->ifa_flags & IFF_UP) || each->ifa_flags & IFF_LOOPBACK)
					continue;
				if (const char* only = only_interface(); only && std::strcmp(only, each->ifa_name) != 0)
					continue;
				const u32 address = end_of(*reinterpret_cast<const sockaddr_in*>(each->ifa_addr)).ip, mask = end_of(*reinterpret_cast<const sockaddr_in*>(each->ifa_netmask)).ip;
				if (each->ifa_flags & IFF_BROADCAST)
				{
					loud.push_back({static_cast<int>(::if_nametoindex(each->ifa_name)), {address, mask, mask >= 0xfffffffe ? 0xffffffff : address | ~mask}});
					continue;
				}
				quiet.insert(each->ifa_name);
				if (each->ifa_flags & IFF_POINTOPOINT && each->ifa_dstaddr && each->ifa_dstaddr->sa_family == AF_INET)
					if (const u32 other = end_of(*reinterpret_cast<const sockaddr_in*>(each->ifa_dstaddr)).ip; other != address)
						small.emplace_back(other, other);
				if (~mask < 1024 && mask != 0xffffffff)
					small.emplace_back(address & mask, address | ~mask);
			}
			if (interfaces)
				::freeifaddrs(interfaces);
			if (const fs::file file{"/proc/net/route"})
			{
				for (const std::string& line : fmt::split(file.to_string(), {"\n"}))
				{
					char name[IFNAMSIZ + 1]{};
					u32 to = 0, mask = 0;
					if (std::sscanf(line.c_str(), "%16s %x %*x %*x %*d %*d %*d %x", name, &to, &mask) == 3 && quiet.contains(name) && ~ntohl(mask) < 1024)
						small.emplace_back(ntohl(to), ntohl(to) | ~ntohl(mask));
				}
			}
			lock.lock();
			s_own = std::move(own);
			s_named.clear();
			for (const End& end : named)
				s_named.insert(end.ip);
			s_nets.clear();
			for (const auto& [index, net] : loud)
			{
				s_nets.push_back(net);
				broadcast(index, net.everyone, greeting(hello, number_for(net.everyone), static_cast<u32>(time), 0));
			}

			for (int i = 0; i < copies; i++)
				greet({INADDR_LOOPBACK, static_cast<u16>(first_port + i)});
			for (const End& end : named)
				greet(end);
			for (const u32 ip : devices)
				for (int i = 0; i < (all_ports ? copies : 1); i++)
					greet({ip, static_cast<u16>(first_port + i)});
			if (time >= next_sweep && sweep.empty())
			{
				std::set<u32> addresses;
				for (const auto& [first, last] : small)
					for (u32 a = first; a - first <= last - first && addresses.size() < 4096; a++)
						addresses.insert(a);
				// The other ports after the first, and not every time: the first copy on a computer can have left
				const int ports = sweeps++ % 3 == 0 && addresses.size() <= 1024 ? copies : 1;
				for (int i = 0; i < ports; i++)
					for (const u32 ip : addresses)
						sweep.push_back({ip, static_cast<u16>(first_port + i)});
				next_sweep = time + (alone ? 15'000 : 60'000);
			}
		}
	}

	// Called with the lock, as is use()
	void begin()
	{
		if (!s_on || s_started)
			return;
		s_started = true;
		s_began = now();
		s_net = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
		s_wake = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
		const int yes = 1, room = 4 << 20, split = IP_PMTUDISC_DONT;
		::setsockopt(s_net, SOL_SOCKET, SO_BROADCAST, &yes, sizeof(yes));
		::setsockopt(s_net, SOL_SOCKET, SO_RCVBUF, &room, sizeof(room));
		::setsockopt(s_net, SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
		// What is larger than a tunnel carries goes in parts
		::setsockopt(s_net, IPPROTO_IP, IP_MTU_DISCOVER, &split, sizeof(split));
		keep_to_interface(s_net);
		bool bound = false;
		for (int i = 0; i <= copies && !bound; i++)
		{
			const sockaddr_in at = s_lan ? native({0, static_cast<u16>(i < copies ? first_port + i : 0)}) : native({INADDR_LOOPBACK, 0});
			bound = ::bind(s_net, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) == 0;
		}
		sockaddr_in at{};
		socklen_t size = sizeof(at);
		::getsockname(s_net, reinterpret_cast<sockaddr*>(&at), &size);
		if (!bound || s_wake < 0)
		{
			lan_log.error("There is no network: error %d", errno);
			s_on = false;
			return;
		}
		if (s_lan)
			lan_log.notice("Port %d (UDP) is open", ntohs(at.sin_port));
		std::random_device random;
		for (u8& byte : s_secret)
			byte = static_cast<u8>(random());
		s_look_now = true;
		std::thread(receive_loop).detach();
		if (s_lan)
			std::thread(look_loop).detach();
	}

	// The game uses the network
	void use()
	{
		begin();
		if (!s_on || std::exchange(s_used, true))
			return;
		lan_log.notice("The game uses the network");
		s_look_now = true;
		s_look.notify_all();
	}

	// So that the other thread waits for a new socket too
	void wake()
	{
		const u64 one = 1;
		if (s_wake >= 0 && ::write(s_wake, &one, sizeof(one)) < 0)
			lan_log.trace("It is awake already");
	}

	// ---- what the sockets have in common

	bool free_port(u16 port, bool datagram)
	{
		return std::none_of(s_sockets.begin(), s_sockets.end(), [&](const auto& s) { return s.second.port == port && s.second.datagram == datagram; });
	}

	u16 any_port(bool datagram)
	{
		u16 port;
		do
		{
			port = s_next_port;
			s_next_port = s_next_port == 65535 ? 49152 : s_next_port + 1;
		} while (!free_port(port, datagram));
		return port;
	}

	std::pair<const u64, Peer>* find_peer(u32 ip)
	{
		for (auto& each : s_peers)
			if (each.second.address == ip)
				return &each;
		for (auto& each : s_peers)
			for (const Way& w : each.second.ways)
				if (w.end.ip == ip && !is_loopback(ip))
					return &each;
		return nullptr;
	}

	std::string own_id(const std::string& folder)
	{
		// In a file of its own, together with what is different for a copy of the folder and on another computer
		const std::string path = folder + "/console-id";
		std::string id;
		if (const fs::file file{path}; file && file.size() == 32)
			id = file.to_string();
		if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != umax)
		{
			std::random_device random;
			id = fmt::format("%08x%08x%08x%08x", random(), random(), random(), random());
			if (fs::pending_file file(path); !file.file || file.file.write(id.data(), id.size()) != id.size() || !file.commit())
				lan_log.error("%s can't be written", path);
		}
		struct stat about{};
		::stat(folder.c_str(), &about);
		id += fmt::format("/%u/", u64{about.st_ino});
		if (const fs::file file{"/etc/machine-id"}; file && file.size() < 100)
			id += file.to_string();
		std::string out(20, '\0');
		sha1(reinterpret_cast<const u8*>(id.data()), id.size(), reinterpret_cast<u8*>(out.data()));
		return out;
	}
}

lan::Console lan::start(bool on, bool internet, const std::string& folder, const std::string& peers, const std::string& name)
{
	s_on = on || internet;
	s_lan = on;
	s_internet = internet;
	s_wanted_peers = peers;
	Console console;
	const std::string id = own_id(folder);
	std::memcpy(&console.id, id.data(), 16);
	std::memcpy(s_mac.data(), id.data() + 14, 6);
	s_mac[0] = (s_mac[0] & 0xfc) | 0x02; // not a maker's, and of one console
	std::memcpy(&s_id, id.data() + 2, 8);
	s_id |= !s_id;
	s_address = 0x0a000000 | u32{u8(id[10])} << 16 | u32{u8(id[11])} << 8 | (1 + u8(id[12]) % 254);
	NamesSetup names{};
	names.given = name.c_str();
	names.folder = folder.c_str();
	names.id = s_id;
	names.players = 1;
	names.log = [](const char* line) { lan_log.notice("Names: %s", line); };
	names_start(&names);
	char own[NAMES_LONGEST + 1];
	names_player(1, own);
	console.name = own;
	if (s_internet)
		lan_log.notice("The game can use the internet");
	if (s_lan)
		lan_log.notice("This console is %s, %s", console.name, text(s_address));
	else
		lan_log.notice("The local network is off. The player is %s", console.name);
	std::lock_guard lock(s_mutex);
	begin();
	return console;
}

std::string lan::player_name()
{
	names_told();
	char name[NAMES_LONGEST + 1];
	names_player(1, name);
	static std::mutex mutex;
	static std::string told;
	std::lock_guard lock(mutex);
	if (told != name)
		lan_log.notice("Names: the game is told that the player is %s", name);
	return told = name;
}

void lan::stop()
{
	// The game's end isn't kept waiting
	if (std::unique_lock lock(s_mutex, std::try_to_lock); lock && s_started && s_net >= 0)
		for (auto& [id, peer] : s_peers)
			for (const Way& w : peer.ways)
				send_to(w.end, packet(bye));
}

const std::array<u8, 6>& lan::mac() { return s_mac; }
u32 lan::address() { return htonl(s_address); }
u32 lan::netmask() { return htonl(0xff000000); }

bool lan::in_match()
{
	const s64 time = now(), sent = s_sent, received = s_received;
	return sent && received && time - sent < 30'000 && time - received < 30'000;
}

int lan::open(int type)
{
	if (type != SOCK_DGRAM)
	{
		const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
		if (fd < 0)
			return fd;
		keep_to_interface(fd);
		std::lock_guard lock(s_mutex);
		s_sockets[fd] = {};
		return fd;
	}
	int ends[2];
	if (::socketpair(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, ends) != 0)
		return -1;
	const int room = 1 << 20;
	::setsockopt(ends[1], SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
	std::lock_guard lock(s_mutex);
	Socket& own = s_sockets[ends[0]] = {};
	own.datagram = true;
	own.inner = ends[1];
	return ends[0];
}

void lan::closing(int fd)
{
	std::lock_guard lock(s_mutex);
	const auto found = s_sockets.find(fd);
	if (found == s_sockets.end())
		return;
	const bool listening = found->second.listening;
	for (const int each : {found->second.inner, found->second.direct})
		if (each >= 0)
			::close(each);
	s_sockets.erase(found);
	if (listening && s_started)
		greet_peers();
}

int lan::bind(int fd, const sockaddr_in& wanted)
{
	const End end = end_of(wanted);
	std::lock_guard lock(s_mutex);
	Socket& own = s_sockets[fd];
	if (own.port)
		return failed(EINVAL);
	if (end.ip && end.ip != s_address && !is_loopback(end.ip) && !is_everyone(end.ip))
		return failed(EADDRNOTAVAIL);
	for (const auto& [other, socket] : s_sockets)
		if (other != fd && end.port && socket.port == end.port && socket.datagram == own.datagram && socket.loopback == is_loopback(end.ip) && (!own.reusable || !socket.reusable || socket.listening))
			return failed(EADDRINUSE);
	own.port = end.port ? end.port : any_port(own.datagram);
	own.loopback = is_loopback(end.ip);
	own.any = !end.ip;
	lan_log.notice("The game has port %d (%s)", own.port, own.datagram ? "UDP" : "TCP");
	if (!own.loopback)
		use();
	return 0;
}

int lan::listen(int fd, int backlog)
{
	std::lock_guard lock(s_mutex);
	Socket& own = s_sockets[fd];
	if (own.datagram)
		return failed(EOPNOTSUPP);
	if (!own.bound)
	{
		if (!own.port)
			own.port = any_port(false);
		const u32 ip = own.loopback || !s_lan ? INADDR_LOOPBACK : INADDR_ANY;
		const int yes = 1, wait = 5;
		// What comes in says first who it is: nothing is accepted before that is there
		::setsockopt(fd, IPPROTO_TCP, TCP_DEFER_ACCEPT, &wait, sizeof(wait));
		::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
		sockaddr_in at = native({ip, own.port});
		if (::bind(fd, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) != 0)
		{
			// Another program has it. The other consoles are told which it is
			at.sin_port = 0;
			if (::bind(fd, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) != 0)
				return -1;
		}
		own.bound = true;
	}
	if (const int result = ::listen(fd, backlog); result != 0)
		return result;
	own.listening = true;
	if (!own.loopback)
		use();
	if (s_started)
		greet_peers();
	return 0;
}

int lan::accept(int fd, sockaddr_storage& from)
{
	while (true)
	{
		sockaddr_in address{};
		socklen_t size = sizeof(address);
		const int result = ::accept4(fd, reinterpret_cast<sockaddr*>(&address), &size, SOCK_CLOEXEC | SOCK_NONBLOCK);
		if (result < 0)
			return result;
		std::lock_guard lock(s_mutex);
		const u16 port = s_sockets[fd].port;
		End end = end_of(address);
		Socket socket;
		socket.other = true;
		u8 opening[opening_size]{};
		const ssize_t first = ::recv(result, opening, 4, MSG_PEEK | MSG_DONTWAIT);
		if (first > 0 && first < 4 && std::memcmp(opening, stream_mark, first) == 0)
		{
			// The beginning of a console's, which would reach the game as a stranger's
			lan_log.notice("A connection from %s:%d has only begun to say who it is", text(end.ip), end.port);
			::close(result);
			continue;
		}
		if (first == 4 && std::memcmp(opening, stream_mark, 4) == 0)
		{
			Reader in{opening + 4, opening + sizeof(opening)};
			const bool whole = ::recv(result, opening, sizeof(opening), MSG_DONTWAIT) == static_cast<ssize_t>(sizeof(opening));
			const u8 its_version = in.get<u8>();
			const u8 loopback = in.get<u8>();
			const u16 from_port = in.get<u16>(), to_port = in.get<u16>();
			const u64 to = in.get<u64>(), id = in.get<u64>();
			const auto peer = s_peers.find(id);
			if (!whole || its_version != version || to != s_id || to_port != port || (id == s_id ? !is_loopback(end.ip) : peer == s_peers.end()))
			{
				lan_log.notice("A connection from %s:%d isn't meant for this console, or it isn't known", text(end.ip), end.port);
				::close(result);
				continue;
			}
			socket.other = id != s_id;
			end = {id != s_id ? peer->second.typed ? peer->second.typed : peer->second.address : loopback ? u32{INADDR_LOOPBACK} : s_address, from_port};
		}
		else if (!(is_outside(end.ip) ? s_internet : s_lan))
		{
			lan_log.notice("A connection from %s:%d is from a network that the game doesn't use", text(end.ip), end.port);
			::close(result);
			continue;
		}
		socket.port = port;
		socket.to = end;
		s_sockets[result] = std::move(socket);
		give(from, end);
		return result;
	}
}

int lan::connect(int fd, const sockaddr_in& wanted)
{
	const End end = end_of(wanted);
	std::lock_guard lock(s_mutex);
	Socket& own = s_sockets[fd];
	// Names are looked up by a server that would ask the internet
	if (end.port == 53 && !s_internet)
	{
		lan_log.notice("No names are looked up at %s", text(end.ip));
		return failed(EHOSTUNREACH);
	}
	if (own.datagram)
	{
		if (!own.port)
		{
			own.port = any_port(true);
			use();
		}
		own.to = end;
		if (!is_everyone(end.ip) && !end.ip)
			own.to.ip = s_address;
		return 0;
	}
	if (own.to.port && state(fd) != TCP_CLOSE)
		return ::connect(fd, reinterpret_cast<const sockaddr*>(&wanted), sizeof(wanted)); // how far it is
	own.opening.clear();
	if (is_everyone(end.ip))
		return failed(ENETUNREACH);
	if (!own.port)
		own.port = any_port(false);

	End to = end;
	u64 id = 0;
	if (is_loopback(end.ip) || end.ip == s_address || !end.ip)
	{
		id = s_id;
		to = {INADDR_LOOPBACK, 0};
		for (const auto& [other, socket] : s_sockets)
		{
			sockaddr_in local{};
			socklen_t size = sizeof(local);
			if (!socket.datagram && socket.listening && socket.port == end.port && ::getsockname(other, reinterpret_cast<sockaddr*>(&local), &size) == 0)
				to.port = ntohs(local.sin_port);
		}
		if (!to.port)
			return failed(ECONNREFUSED);
	}
	else
	{
		use();
		if (!s_on)
			return failed(EHOSTUNREACH);
		if (const auto peer = find_peer(end.ip))
		{
			id = peer->first;
			if (peer->second.address != end.ip)
				peer->second.typed = end.ip;
			const auto port = peer->second.streams.find(end.port);
			to = {way(peer->second).end.ip, port == peer->second.streams.end() ? end.port : port->second};
			own.other = true;
		}
		else if (end.port == 53)
			to = name_server(end);
		else if (s_own.contains(end.ip))
		{
			// Other programs on this computer aren't the game's to talk to, by this address no more than by 127.0.0.1
			lan_log.notice("%s is this computer", text(end.ip));
			return failed(ECONNREFUSED);
		}
		else if (!(is_outside(end.ip) ? s_internet : s_lan))
		{
			lan_log.notice("%s is on a network that the game doesn't use", text(end.ip));
			return failed(EHOSTUNREACH);
		}
	}
	if (id)
	{
		own.opening.assign(stream_mark, stream_mark + 4);
		put(own.opening, version);
		put(own.opening, static_cast<u8>(is_loopback(end.ip)));
		put(own.opening, own.port);
		put(own.opening, end.port);
		put(own.opening, id);
		put(own.opening, s_id);
		put_ip(own.opening, s_address);
		own.opening.resize(opening_size);
	}
	own.to = end;
	const sockaddr_in at = native(to);
	const int result = ::connect(fd, reinterpret_cast<const sockaddr*>(&at), sizeof(at));
	const int error = errno;
	open_stream(fd, own);
	wake();
	errno = error;
	return result;
}

ssize_t lan::send(int fd, const void* data, usz size, int flags)
{
	sockaddr_in to{};
	{
		std::lock_guard lock(s_mutex);
		Socket& own = s_sockets[fd];
		if (own.datagram)
		{
			if (!own.to.port)
				return failed(EDESTADDRREQ);
			to = native(own.to);
		}
		else
		{
			open_stream(fd, own);
			if (!own.opening.empty() && is_established(fd))
				return failed(EAGAIN);
			const ssize_t result = ::send(fd, data, size, flags | MSG_NOSIGNAL);
			if (result > 0 && own.other)
				s_sent = now();
			return result;
		}
	}
	return sendto(fd, data, size, flags, to);
}

ssize_t lan::sendto(int fd, const void* data, usz size, int, const sockaddr_in& wanted)
{
	const End end = end_of(wanted);
	const u8* const what = static_cast<const u8*>(data);
	std::lock_guard lock(s_mutex);
	Socket& own = s_sockets[fd];
	if (size > largest)
		return failed(EMSGSIZE);
	if (!end.port)
		return failed(EADDRNOTAVAIL);
	const bool everyone = is_everyone(end.ip);
	if (end.port == 53 && end.ip != s_address && !s_internet)
		return failed(EHOSTUNREACH);
	if (!own.port)
		own.port = any_port(true);
	if (!end.ip || is_loopback(end.ip) || end.ip == s_address)
	{
		hand_out(end.port, {is_loopback(end.ip) ? u32{INADDR_LOOPBACK} : s_address, own.port}, true, what, size);
		return size;
	}
	use();
	if (!s_on)
		return failed(EHOSTUNREACH);

	std::vector<u8> out = packet(Kind::data);
	put(out, own.port);
	put(out, end.port);
	put(out, everyone ? to_everyone : u8{0});
	out.insert(out.end(), what, what + size);
	if (everyone)
	{
		int allowed = 1;
		socklen_t length = sizeof(allowed);
		if (!is_multicast(end.ip) && (::getsockopt(fd, SOL_SOCKET, SO_BROADCAST, &allowed, &length) != 0 || !allowed))
			return failed(EACCES);
		for (auto& [id, peer] : s_peers)
			send_to(way(peer).end, out);
		// A console hears its own too
		hand_out(end.port, {s_address, own.port}, false, what, size);
		s_recent.push_back({now(), std::move(out)});
		if (s_recent.size() > 32)
			s_recent.pop_front();
		return size;
	}
	if (const auto peer = find_peer(end.ip))
	{
		// A game that was given its real address waits for an answer from that
		if (peer->second.address != end.ip)
			peer->second.typed = end.ip;
		send_to(way(peer->second).end, out);
		s_sent = now();
		return size;
	}
	// Somebody else's, or a console that isn't known yet
	const bool outside = is_outside(end.ip);
	if (end.port != 53 && !(outside ? s_internet : s_lan))
		return failed(EHOSTUNREACH);
	// As for a stream: lost, as on any network
	if (end.port != 53 && s_own.contains(end.ip))
		return size;
	if (own.direct < 0)
	{
		own.direct = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
		if (own.direct < 0)
			return -1;
		keep_to_interface(own.direct);
		sockaddr_in at = native({0, own.port});
		if (::bind(own.direct, reinterpret_cast<const sockaddr*>(&at), sizeof(at)) != 0)
			lan_log.notice("Port %d is another program's", own.port);
		wake();
	}
	if (s_lan && !outside && end.port != 53 && s_told.size() < most_candidates && s_told.emplace(End{end.ip, first_port}, now()).second)
		greet({end.ip, first_port});
	if (end.port == 53)
		own.asked = end;
	const sockaddr_in to = end.port == 53 ? native(name_server(end)) : wanted;
	::sendto(own.direct, data, size, MSG_NOSIGNAL, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
	return size;
}

ssize_t lan::recvfrom(int fd, void* data, usz size, int flags, sockaddr_storage& from)
{
	from = {};
	std::unique_lock lock(s_mutex);
	Socket& own = s_sockets[fd];
	if (!own.datagram)
	{
		open_stream(fd, own);
		const ssize_t result = ::recv(fd, data, size, flags);
		if (result > 0 && own.other)
			s_received = now();
		if (result >= 0)
			give(from, own.to);
		return result;
	}
	Envelope envelope{};
	iovec parts[2]{{&envelope, sizeof(envelope)}, {data, size}};
	msghdr message{};
	message.msg_iov = parts;
	message.msg_iovlen = 2;
	const ssize_t result = ::recvmsg(fd, &message, (flags & MSG_PEEK) | MSG_DONTWAIT);
	if (result < static_cast<ssize_t>(sizeof(envelope)))
		return result < 0 ? result : 0;
	while (!own.waiting.empty() && ::send(own.inner, own.waiting.front().data(), own.waiting.front().size(), MSG_DONTWAIT | MSG_NOSIGNAL) >= 0)
		own.waiting.pop_front();
	if (envelope.addressed && envelope.ip != s_address && !is_loopback(envelope.ip))
		s_received = now();
	give(from, {envelope.ip, envelope.port});
	return result - sizeof(envelope);
}

int lan::getsockname(int fd, sockaddr_storage& address)
{
	std::lock_guard lock(s_mutex);
	const Socket& own = s_sockets[fd];
	give(address, {own.loopback || is_loopback(own.to.ip) ? u32{INADDR_LOOPBACK} : own.any && !own.to.port ? 0 : s_address, own.port});
	return 0;
}

int lan::getpeername(int fd, sockaddr_storage& address)
{
	std::lock_guard lock(s_mutex);
	const Socket& own = s_sockets[fd];
	if (!own.to.port || (!own.datagram && !is_established(fd)))
		return failed(ENOTCONN);
	give(address, own.to);
	return 0;
}

void lan::set_reusable(int fd, bool reusable)
{
	std::lock_guard lock(s_mutex);
	s_sockets[fd].reusable = reusable;
}

bool lan::reusable(int fd)
{
	std::lock_guard lock(s_mutex);
	return s_sockets[fd].reusable;
}
