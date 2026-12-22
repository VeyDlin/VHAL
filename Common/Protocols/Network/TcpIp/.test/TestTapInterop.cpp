#include "TapLink.h"
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <thread>

#ifdef __linux__
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif


// The interop test of the TCP/IP stack with the Linux kernel, over a TAP device that the environment names in VHAL_TAP. The device is made
// outside the program (see TapLink.h and the CI step of test.yml): the kernel owns 10.200.0.1/24 on it, and this stack has 10.200.0.2.
// The program runs the kernel's ping in a child process, and it polls the stack while the child runs, on the real clock. Its kernel sockets
// are ordinary non-blocking UDP sockets.
//
// Without VHAL_TAP the program prints VHAL_SKIP: and passes, so the test is reported as skipped. With VHAL_TAP set and the device not usable,
// the test fails. Outside Linux there is no TAP link, so a set VHAL_TAP fails there too.

#ifdef __linux__
namespace TapInteropTest {


using TcpIp::UdpDatagram;
using TcpIp::UdpSocket;


inline constexpr Ipv4Address ourAddress(10, 200, 0, 2);
inline constexpr Ipv4Address kernelAddress(10, 200, 0, 1);
inline constexpr Ipv4Address netmask24(255, 255, 255, 0);
inline constexpr uint16 ourPort = 6001U;
inline constexpr Endpoint ourEndpoint{ ourAddress, ourPort };
inline constexpr uint16 kernelPort = 5001U;
inline constexpr uint16 closedPort = 7001U;
inline constexpr std::size_t maximumPayload = 1472U;
inline constexpr uint32 waitLimitMs = 20000U;


// The clock of the interface: the milliseconds of the steady clock.
inline uint32 MonotonicMs() {
	std::chrono::milliseconds now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch());
	return static_cast<uint32>(now.count());
}


// The interface of the test: a clock, 4 UDP sockets and the statistics, which the ping case reads.
inline constexpr auto BuildTapInterface() {
	return TcpIp::InterfaceBuilder().Clock<&MonotonicMs>().Udp(4U, 2048U).Statistics();
}


using TapInterface = TcpIp::Interface<&BuildTapInterface>;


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


// A non-blocking kernel UDP socket bound to address and port. -1 when the kernel refuses it, for example when the device has no such address.
inline int OpenKernelUdp(Ipv4Address address, uint16 port) {
	int descriptor = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
	if (descriptor < 0) {
		return -1;
	}

	sockaddr_in local = ToSockaddr(address, port);
	if (bind(descriptor, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) < 0) {
		close(descriptor);
		return -1;
	}

	return descriptor;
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


// The endpoint of a socket address, with the address taken as the bytes of the network.
inline Endpoint FromSockaddr(const sockaddr_in& address) {
	Endpoint result{};
	std::memcpy(result.address.bytes, &address.sin_addr, Ipv4Address::size);
	result.port = ntohs(address.sin_port);
	return result;
}


// Receives one datagram on the kernel socket, polling the stack while it waits. The length, or -1 at the time-out. The sender is written to
// from, so the caller can check that the stack sent from its own endpoint.
inline ssize_t ReceiveOnKernel(int kernel, std::span<uint8> buffer, TapInterface& stack, Endpoint& from) {
	uint32 start = MonotonicMs();
	while (!Expired(start, waitLimitMs)) {
		stack.Poll();
		sockaddr_in sender{};
		socklen_t senderLength = sizeof(sender);
		ssize_t received = recvfrom(kernel, buffer.data(), buffer.size(), 0, reinterpret_cast<sockaddr*>(&sender), &senderLength);
		if (received >= 0) {
			from = FromSockaddr(sender);
			return received;
		}

		Pause();
	}

	return -1;
}


// Receives one datagram on the stack's socket, polling the stack while it waits. False at the time-out, or when the stack reports an error.
inline bool ReceiveOnStack(TapInterface& stack, UdpSocket socket, std::span<uint8> buffer, UdpDatagram& datagram) {
	uint32 start = MonotonicMs();
	while (!Expired(start, waitLimitMs)) {
		stack.Poll();
		Result<UdpDatagram> received = stack.ReceiveFrom(socket, buffer);
		if (received.IsOk()) {
			datagram = received.Value();
			return true;
		}

		if (received.Error() != ResultStatus::timeout) {
			return false;
		}

		Pause();
	}

	return false;
}


// The ping of the kernel to our address: three echo requests, all answered, and the child exits with status 0. The stack is polled while the
// child runs.
inline void PingIsAnswered(TapInterface& stack) {
	char pingProgram[] = "ping";
	char countFlag[] = "-c";
	char countValue[] = "3";
	char waitFlag[] = "-W";
	char waitValue[] = "2";
	char numeric[] = "-n";
	char target[] = "10.200.0.2";
	char* arguments[] = { pingProgram, countFlag, countValue, waitFlag, waitValue, numeric, target, nullptr };

	pid_t child = fork();
	if (child < 0) {
		VHAL_CHECK(false);
		return;
	}

	if (child == 0) {
		execvp(pingProgram, arguments);
		_exit(127);
	}

	int status = 0;
	bool exited = false;
	uint32 start = MonotonicMs();
	while (!exited && !Expired(start, waitLimitMs)) {
		stack.Poll();
		if (waitpid(child, &status, WNOHANG) == child) {
			exited = true;
		} else {
			Pause();
		}
	}

	if (!exited) {
		kill(child, SIGKILL);
		static_cast<void>(waitpid(child, &status, 0));
	}

	VHAL_CHECK(exited);
	VHAL_CHECK(exited && WIFEXITED(status) && WEXITSTATUS(status) == 0);
	VHAL_CHECK_EQ(stack.GetStatistics().echoRepliesSent, 3U);
}


// A datagram each way, at three sizes up to the largest UDP payload of an Ethernet frame. First the stack sends to the kernel, which echoes
// it back; then the kernel sends to the stack, which echoes it back. Each payload comes back byte for byte, from the right endpoint.
inline void UdpEchoBothWays(TapInterface& stack) {
	int kernel = OpenKernelUdp(kernelAddress, kernelPort);
	VHAL_CHECK(kernel >= 0);
	if (kernel < 0) {
		return;
	}

	Result<UdpSocket> opened = stack.OpenUdp(ourPort);
	VHAL_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		close(kernel);
		return;
	}

	UdpSocket ours = opened.Value();
	Endpoint kernelEndpoint{ kernelAddress, kernelPort };
	sockaddr_in ourSocketAddress = ToSockaddr(ourAddress, ourPort);
	std::array<std::size_t, 3> sizes = { 1U, 64U, maximumPayload };

	for (std::size_t size : sizes) {
		std::array<uint8, maximumPayload> outgoing{};
		std::span<uint8> outgoingBytes(outgoing.data(), size);
		FillPattern(outgoingBytes, 0x5AU);
		VHAL_CHECK_EQ(stack.SendTo(ours, kernelEndpoint, outgoingBytes), ResultStatus::ok);

		std::array<uint8, maximumPayload> inbound{};
		Endpoint stackSender{};
		ssize_t fromStack = ReceiveOnKernel(kernel, inbound, stack, stackSender);
		VHAL_CHECK_EQ(fromStack, static_cast<ssize_t>(size));
		VHAL_CHECK(stackSender == ourEndpoint);
		VHAL_CHECK(fromStack == static_cast<ssize_t>(size) && SameBytes(std::span<const uint8>(inbound.data(), size), outgoingBytes));
		if (fromStack != static_cast<ssize_t>(size)) {
			break;
		}

		ssize_t echoed = sendto(kernel, inbound.data(), size, 0, reinterpret_cast<const sockaddr*>(&ourSocketAddress), sizeof(ourSocketAddress));
		VHAL_CHECK_EQ(echoed, static_cast<ssize_t>(size));

		std::array<uint8, maximumPayload> back{};
		UdpDatagram datagram;
		bool arrived = ReceiveOnStack(stack, ours, back, datagram);
		VHAL_CHECK(arrived);
		VHAL_CHECK(arrived && datagram.size == size && !datagram.truncated);
		VHAL_CHECK(arrived && datagram.from == kernelEndpoint);
		VHAL_CHECK(arrived && SameBytes(std::span<const uint8>(back.data(), datagram.size), outgoingBytes));
	}

	for (std::size_t size : sizes) {
		std::array<uint8, maximumPayload> outgoing{};
		std::span<uint8> outgoingBytes(outgoing.data(), size);
		FillPattern(outgoingBytes, 0xA5U);
		ssize_t sent = sendto(kernel, outgoing.data(), size, 0, reinterpret_cast<const sockaddr*>(&ourSocketAddress), sizeof(ourSocketAddress));
		VHAL_CHECK_EQ(sent, static_cast<ssize_t>(size));

		std::array<uint8, maximumPayload> inbound{};
		UdpDatagram datagram;
		bool arrived = ReceiveOnStack(stack, ours, inbound, datagram);
		VHAL_CHECK(arrived);
		VHAL_CHECK(arrived && datagram.size == size && !datagram.truncated);
		if (!arrived || datagram.size != size) {
			break;
		}

		VHAL_CHECK_EQ(stack.SendTo(ours, kernelEndpoint, std::span<const uint8>(inbound.data(), size)), ResultStatus::ok);
		std::array<uint8, maximumPayload> returned{};
		Endpoint returnedSender{};
		ssize_t fromKernel = ReceiveOnKernel(kernel, returned, stack, returnedSender);
		VHAL_CHECK(returnedSender == ourEndpoint);
		VHAL_CHECK(fromKernel == static_cast<ssize_t>(size) && SameBytes(std::span<const uint8>(returned.data(), size), outgoingBytes));
	}

	VHAL_CHECK_EQ(stack.CloseUdp(ours), ResultStatus::ok);
	close(kernel);
}


// A datagram from the kernel to a port that the stack does not hold: the stack answers with ICMP Port Unreachable, and the kernel's connected
// socket reports ECONNREFUSED on its next call.
inline void ClosedUdpPortIsRefused(TapInterface& stack) {
	int connected = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
	VHAL_CHECK(connected >= 0);
	if (connected < 0) {
		return;
	}

	sockaddr_in target = ToSockaddr(ourAddress, closedPort);
	VHAL_CHECK(connect(connected, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) == 0);
	std::array<uint8, 1> probe = { 0x42U };
	VHAL_CHECK(send(connected, probe.data(), probe.size(), 0) == 1);

	std::array<uint8, 16> buffer{};
	ssize_t received = -1;
	int error = 0;
	uint32 start = MonotonicMs();
	while (!Expired(start, waitLimitMs)) {
		stack.Poll();
		received = recv(connected, buffer.data(), buffer.size(), 0);
		if (received >= 0) {
			break;
		}

		error = errno;
		if (error != EAGAIN) {
			break;
		}

		Pause();
	}

	VHAL_CHECK(received < 0);
	VHAL_CHECK_EQ(error, ECONNREFUSED);
	close(connected);
}


// The whole run over an open TAP device. A device that does not open fails the test.
inline void RunInterop(const char* tapName) {
	TapLink link;
	ResultStatus opened = link.Open(tapName);
	VHAL_CHECK_EQ(opened, ResultStatus::ok);
	if (opened != ResultStatus::ok) {
		std::fprintf(stderr, "TestTapInterop: the TAP device %s did not open. Its CI step or the container must make it first.\n", tapName);
		return;
	}

	TapInterface stack(link);
	VHAL_CHECK_EQ(stack.SetAddress(ourAddress, netmask24, Ipv4Address()), ResultStatus::ok);
	PingIsAnswered(stack);
	UdpEchoBothWays(stack);
	ClosedUdpPortIsRefused(stack);
}


} // namespace TapInteropTest
#endif


int main() {
	const char* tapName = std::getenv("VHAL_TAP");
	if (tapName == nullptr) {
		std::printf("VHAL_SKIP: VHAL_TAP is not set: name a TAP device of Linux with 10.200.0.1/24 to run the kernel interop test\n");
		return 0;
	}

#ifdef __linux__
	TapInteropTest::RunInterop(tapName);
	return VhalCheck::Finish("TestTapInterop");
#else
	std::fprintf(stderr, "VHAL_TAP is set, but the TAP link is Linux only: the interop test cannot run here\n");
	return 1;
#endif
}
