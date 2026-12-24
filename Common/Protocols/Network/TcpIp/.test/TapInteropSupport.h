#pragma once
// The support of the interop tests with the Linux kernel over a TAP device: the addresses of the two ends, the clock of the real time, the
// pause between two polls, the socket addresses, the entry of a program and its skip. Each program has its own cases. Both need one TAP device
// at a time, so both carry the RESOURCE_LOCK of vhal_test (see VhalTest.cmake).
//
// The device is made outside the program (see TapLink.h and the CI step of test.yml): the kernel owns 10.200.0.1/24 on it, and this stack has
// 10.200.0.2. Without VHAL_TAP the program prints VHAL_SKIP: and passes. With VHAL_TAP set and the device not usable, the program fails. Outside
// Linux there is no TAP link, so a set VHAL_TAP fails there too.
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <thread>

#ifdef __linux__
#include "TapLink.h"
#include <arpa/inet.h>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif


namespace TapInteropTest {


// The function of a program that runs its cases over the open device: it gets the name of the device.
using TapRunner = void (*)(const char* tapName);


// The entry of an interop program. Without VHAL_TAP it prints the skip line and returns 0; with it, off Linux it fails, and on Linux it runs the
// cases of run and reports the checks under the name of the program.
inline int RunTapProgram(const char* program, TapRunner run) {
	const char* tapName = std::getenv("VHAL_TAP");
	if (tapName == nullptr) {
		std::printf("VHAL_SKIP: VHAL_TAP is not set: name a TAP device of Linux with 10.200.0.1/24 to run the kernel interop test\n");
		return 0;
	}

#ifdef __linux__
	run(tapName);
	return VhalCheck::Finish(program);
#else
	static_cast<void>(run);
	static_cast<void>(program);
	std::fprintf(stderr, "VHAL_TAP is set, but the TAP link is Linux only: the interop test cannot run here\n");
	return 1;
#endif
}


#ifdef __linux__
inline constexpr Ipv4Address ourAddress(10, 200, 0, 2);
inline constexpr Ipv4Address kernelAddress(10, 200, 0, 1);
inline constexpr Ipv4Address netmask24(255, 255, 255, 0);
inline constexpr uint32 waitLimitMs = 20000U;


// The clock of the interface: the milliseconds of the steady clock.
inline uint32 MonotonicMs() {
	std::chrono::milliseconds now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch());
	return static_cast<uint32>(now.count());
}


// Lets the other processes and the TAP device run for a millisecond between two polls.
inline void Pause() {
	std::this_thread::sleep_for(std::chrono::milliseconds(1));
}


// True once more than limitMs have passed since start. The subtraction wraps, so the clock may wrap too.
inline bool Expired(uint32 start, uint32 limitMs) {
	return MonotonicMs() - start > limitMs;
}


// The socket address of an IPv4 address and a port, in network byte order.
inline sockaddr_in ToSockaddr(Ipv4Address address, uint16 port) {
	sockaddr_in result{};
	result.sin_family = AF_INET;
	result.sin_port = htons(port);
	std::memcpy(&result.sin_addr, address.bytes, Ipv4Address::size);
	return result;
}


// The endpoint of a socket address, with the address taken as the bytes of the network.
inline Endpoint FromSockaddr(const sockaddr_in& address) {
	Endpoint result{};
	std::memcpy(result.address.bytes, &address.sin_addr, Ipv4Address::size);
	result.port = ntohs(address.sin_port);
	return result;
}


// Fills bytes with a pattern that depends on seed, so that two payloads of different seeds never match.
inline void FillPattern(std::span<uint8> bytes, uint8 seed) {
	for (std::size_t offset = 0U; offset < bytes.size(); offset++) {
		bytes[offset] = static_cast<uint8>(seed + offset * 7U);
	}
}


// True when the two spans hold the same bytes.
inline bool SameBytes(std::span<const uint8> first, std::span<const uint8> second) {
	return first.size() == second.size() && std::equal(first.begin(), first.end(), second.begin());
}
#endif


}
