// The console's network (lan.cpp), for RPCS3's sockets. Like the system's functions: -1 and errno. Addresses are as in sockaddr_in.
#pragma once

#include "util/types.hpp"

#include <array>
#include <string>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>

namespace lan
{
	struct Console
	{
		u128 id{};
		std::string name; // the player's
	};

	// Before the core starts. What tells this console from others is kept in the folder. Peers: where to look for others as well,
	// "address or name[:port]", separated by commas. Name: what the player is called, or empty for a drawn one
	// Internet: whether the game reaches anything but other consoles and what is on this computer's networks
	Console start(bool on, bool internet, const std::string& folder, const std::string& peers, const std::string& name);
	// Tells the others that this one is gone
	void stop();

	// For the game: what the player is called now. Others on the network have another name
	std::string player_name();

	const std::array<u8, 6>& mac();
	u32 address();
	u32 netmask();
	// Something was sent to another console and came from one in the last half minute
	bool in_match();

	// A descriptor that can be polled. A datagram socket's isn't one of the internet's: only the functions here know its addresses
	int open(int type);
	void closing(int fd);
	int bind(int fd, const sockaddr_in& address);
	int listen(int fd, int backlog);
	int accept(int fd, sockaddr_storage& from);
	int connect(int fd, const sockaddr_in& to);
	ssize_t send(int fd, const void* data, usz size, int flags);
	ssize_t sendto(int fd, const void* data, usz size, int flags, const sockaddr_in& to);
	ssize_t recvfrom(int fd, void* data, usz size, int flags, sockaddr_storage& from);
	int getsockname(int fd, sockaddr_storage& address);
	int getpeername(int fd, sockaddr_storage& address);
	void set_reusable(int fd, bool reusable);
	bool reusable(int fd);
}
