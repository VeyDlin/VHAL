#include "FaultLink.h"
#include "TapInteropSupport.h"
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <span>

#ifdef __linux__
#include <cerrno>
#include <cstring>
#include <linux/sockios.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#endif


// The interop test of the TCP connections of the stack with the Linux kernel, over the TAP device of TapInteropSupport.h. Our stack is the
// client in most cases, and the kernel is the server. The last cases have the kernel as the client of our listener, which takes its connections
// and hands them out. The cases run on the clean device first, and then
// the first three of them run through a FaultLink in both directions. Each case opens its own device and its own stack.
//
// The stack is polled between the calls of the kernel, on the real clock, and every wait is bounded. The kernel's sockets are non-blocking
// and are read and written in the same loop as the stack.

#ifdef __linux__
namespace TapTcpInteropTest {


using namespace TapInteropTest;
using TcpIp::TcpListener;
using TcpIp::TcpSocket;
using TcpIp::TcpSocketSettings;
using TcpIp::TcpState;
using TcpIp::TcpStatistics;
using TcpIp::TcpStatus;


inline constexpr uint16 kernelTcpPort = 5101U;
inline constexpr uint16 closedKernelTcpPort = 5102U;
inline constexpr uint16 ourClosedTcpPort = 6101U;
inline constexpr uint16 ourListenTcpPort = 6201U;
inline constexpr std::size_t clientCount = 10U;
inline constexpr std::size_t burstClients = 4U;
inline constexpr std::size_t bulkBytes = 1048576U;
inline constexpr std::size_t smallBytes = 102400U;
inline constexpr std::size_t stallBytes = 204800U;
inline constexpr uint32 ringBytes = 16384U;
inline constexpr uint32 stallMs = 3000U;
inline constexpr uint32 eventLimitMs = 10000U;
inline constexpr uint32 drainMs = 500U;
inline constexpr uint32 quietMs = 500U;
inline constexpr uint32 transferLimitMs = 30000U;
inline constexpr uint32 kernelMss = 1460U;
inline constexpr uint16 faultPerThousand = 10U;
inline constexpr uint32 faultSeed = 0x5EEDBEEFU;


// The random source of the stack. The tests need no secrecy, and the connections only need different ports and numbers.
inline uint32 TapRandom() {
	return static_cast<uint32>(std::chrono::steady_clock::now().time_since_epoch().count()) * 2654435761U;
}


// The interface of the test: a clock, one to four TCP connections with rings of 16 KB, and the statistics, which the cases read.
inline constexpr auto BuildTapTcpInterface() {
	return TcpIp::InterfaceBuilder().Clock<&MonotonicMs>().Random<&TapRandom>().Tcp(4U, ringBytes, ringBytes).TcpListeners(1U).Statistics();
}


using TapTcpInterface = TcpIp::Interface<&BuildTapTcpInterface>;


// The link of a stack in the faulty cases: a FaultLink, which the stack polls for its held frames at each poll, since the stack reads the link
// only through PeekFrame().
class FaultyWire : public FaultLink {
public:
	FaultyWire(EthernetLink& inner, uint32 seed) : FaultLink(inner, seed) {
	}


	std::span<const uint8> PeekFrame() override {
		Poll();
		return FaultLink::PeekFrame();
	}
};


// The device of one case, with the link of the stack on it: the device itself on the clean run, and a FaultyWire around it on the faulty run,
// at one per cent of each fault in both directions.
struct CaseRig {
	bool faulty;
	TapLink tap;
	FaultyWire faults;


	explicit CaseRig(bool withFaults) : faulty(withFaults), tap(), faults(tap, faultSeed) {
		FaultRates rates;
		rates.loss = faultPerThousand;
		rates.duplicate = faultPerThousand;
		rates.reorder = faultPerThousand;
		rates.bitFlip = faultPerThousand;
		faults.SetSendRates(rates);
		faults.SetReceiveRates(rates);
	}


	// Opens the device the environment names. False after the check when it does not open.
	bool Open(const char* tapName) {
		ResultStatus status = tap.Open(tapName);
		VHAL_CHECK_EQ(status, ResultStatus::ok);
		return status == ResultStatus::ok;
	}


	// The link the stack is built on.
	EthernetLink& Wire() {
		if (faulty) {
			return faults;
		}

		return tap;
	}
};


// The faults that fired in a faulty run, summed over both directions. A run of 1 MB must fire every kind. A run of 100 KB has about 150 frames,
// too few for each kind to fire at one per cent with a fixed seed, so it must fire at least one. A clean run fires none, and is not checked.
inline void CheckFaultsFired(const CaseRig& rig, bool everyKind) {
	if (!rig.faulty) {
		return;
	}

	FaultCounts sending = rig.faults.GetSendCounts();
	FaultCounts receiving = rig.faults.GetReceiveCounts();
	uint32 lost = sending.lost + receiving.lost;
	uint32 duplicated = sending.duplicated + receiving.duplicated;
	uint32 reordered = sending.reordered + receiving.reordered;
	uint32 flipped = sending.flipped + receiving.flipped;
	std::printf("TestTapTcpInterop: faults fired: lost %u, duplicated %u, reordered %u, flipped %u\n",
		static_cast<unsigned>(lost),
		static_cast<unsigned>(duplicated),
		static_cast<unsigned>(reordered),
		static_cast<unsigned>(flipped));
	if (everyKind) {
		VHAL_CHECK(lost > 0U);
		VHAL_CHECK(duplicated > 0U);
		VHAL_CHECK(reordered > 0U);
		VHAL_CHECK(flipped > 0U);
	} else {
		VHAL_CHECK(lost + duplicated + reordered + flipped > 0U);
	}
}


// A pattern whose bytes depend on their position and on the seed, so that a byte out of place, or a repeated block, is seen.
inline void FillPosition(std::span<uint8> bytes, uint32 seed) {
	for (std::size_t offset = 0U; offset < bytes.size(); offset++) {
		uint32 mixed = static_cast<uint32>(offset) * 2654435761U + seed;
		bytes[offset] = static_cast<uint8>(mixed >> 24U);
	}
}


// The payloads of one case: what each end sends, and the buffers that each end takes into.
struct Payloads {
	std::array<uint8, bulkBytes> ourOut{};
	std::array<uint8, bulkBytes> kernelOut{};
	std::array<uint8, bulkBytes> ourIn{};
	std::array<uint8, bulkBytes> kernelIn{};
};


// The part of a payload that belongs to the connection with the given index, of smallBytes each.
inline std::span<uint8> SliceOf(std::array<uint8, bulkBytes>& array, std::size_t index) {
	return std::span<uint8>(array).subspan(index * smallBytes, smallBytes);
}


// One end's side of a stream: what it sends and what it takes, and how far each has come. The kernel's side also notes the end of the stream
// it reads, the bytes it took beyond its buffer, and a shutdown of its write side that the flow asks for.
struct Flow {
	std::span<const uint8> toSend;
	std::span<uint8> toTake;
	std::size_t sent = 0U;
	std::size_t taken = 0U;
	std::size_t surplus = 0U;
	bool peerEnded = false;
	bool shutdownWhenSent = false;
	bool writeShutDown = false;
	bool kernelFailed = false;
	ResultStatus stopped = ResultStatus::ok;


	bool SendDone() const {
		return sent == toSend.size();
	}


	bool TakeDone() const {
		return taken == toTake.size();
	}


	bool Done() const {
		return SendDone() && TakeDone() && (!shutdownWhenSent || writeShutDown);
	}
};


// One connection of a case: our handle, the kernel's descriptor, and the flow of each end.
struct Connection {
	TcpSocket socket;
	int kernel = -1;
	Flow ours;
	Flow kernelSide;
};


// One non-blocking step of the kernel's end of a flow: it sends what the socket takes, takes what waits, and notes the end of the stream. A
// byte that comes after the flow took its last one is counted as surplus, not stored.
inline void StepKernel(int kernel, Flow& flow) {
	if (!flow.SendDone()) {
		ssize_t wrote = send(kernel, flow.toSend.data() + flow.sent, flow.toSend.size() - flow.sent, MSG_NOSIGNAL);
		if (wrote > 0) {
			flow.sent += static_cast<std::size_t>(wrote);
		} else if (wrote < 0 && errno != EAGAIN) {
			flow.kernelFailed = true;
		}
	}

	if (flow.SendDone() && flow.shutdownWhenSent && !flow.writeShutDown) {
		flow.writeShutDown = true;
		static_cast<void>(shutdown(kernel, SHUT_WR));
	}

	if (flow.peerEnded) {
		return;
	}

	std::array<uint8, 1> probe{};
	std::span<uint8> target = probe;
	if (!flow.TakeDone()) {
		target = flow.toTake.subspan(flow.taken);
	}

	ssize_t got = recv(kernel, target.data(), target.size(), 0);
	if (got > 0) {
		if (flow.TakeDone()) {
			flow.surplus += static_cast<std::size_t>(got);
		} else {
			flow.taken += static_cast<std::size_t>(got);
		}
	} else if (got == 0) {
		flow.peerEnded = true;
	} else if (errno != EAGAIN) {
		flow.kernelFailed = true;
	}
}


// One step of our end of a flow: the stack takes what the ring accepts and what waits in the ring, and a refusal of the stack that is not
// busy or timeout stops the flow. The output of the connection runs inside the calls.
inline void StepOurs(TapTcpInterface& stack, TcpSocket socket, Flow& flow) {
	if (!flow.SendDone()) {
		Result<uint32> accepted = stack.SendTcp(socket, flow.toSend.subspan(flow.sent));
		if (accepted.IsOk()) {
			flow.sent += accepted.Value();
		} else if (accepted.Error() != ResultStatus::busy) {
			flow.stopped = accepted.Error();
		}
	}

	if (!flow.TakeDone()) {
		Result<uint32> received = stack.ReceiveTcp(socket, flow.toTake.subspan(flow.taken));
		if (received.IsOk()) {
			flow.taken += received.Value();
		} else if (received.Error() != ResultStatus::timeout) {
			flow.stopped = received.Error();
		}
	}
}


// True when every connection's two flows are done.
inline bool AllDone(std::span<const Connection> connections) {
	for (const Connection& connection : connections) {
		if (!connection.ours.Done() || !connection.kernelSide.Done()) {
			return false;
		}
	}

	return true;
}


// True when a flow of a connection stopped with an error, or the kernel's end failed.
inline bool AnyFailed(std::span<const Connection> connections) {
	for (const Connection& connection : connections) {
		if (connection.ours.stopped != ResultStatus::ok || connection.kernelSide.kernelFailed) {
			return true;
		}
	}

	return false;
}


// Moves the bytes of every connection in both directions until each flow is done, a flow fails or the time limit passes. The stack is polled
// before and after the kernel's steps. Returns true when every flow is done.
inline bool RunExchange(TapTcpInterface& stack, std::span<Connection> connections, uint32 limitMs) {
	uint32 start = MonotonicMs();
	while (!AllDone(connections) && !AnyFailed(connections) && !Expired(start, limitMs)) {
		stack.Poll();
		for (Connection& connection : connections) {
			StepOurs(stack, connection.socket, connection.ours);
		}

		stack.Poll();
		for (Connection& connection : connections) {
			StepKernel(connection.kernel, connection.kernelSide);
		}

		Pause();
	}

	if (!AllDone(connections)) {
		for (const Connection& connection : connections) {
			std::fprintf(stderr, "TestTapTcpInterop: exchange incomplete: ours sent %u of %u, took %u of %u, stopped %d | kernel sent %u of %u, took %u of %u, surplus %u, ended %d, failed %d\n",
				static_cast<unsigned>(connection.ours.sent), static_cast<unsigned>(connection.ours.toSend.size()), static_cast<unsigned>(connection.ours.taken), static_cast<unsigned>(connection.ours.toTake.size()), static_cast<int>(connection.ours.stopped),
				static_cast<unsigned>(connection.kernelSide.sent), static_cast<unsigned>(connection.kernelSide.toSend.size()), static_cast<unsigned>(connection.kernelSide.taken), static_cast<unsigned>(connection.kernelSide.toTake.size()), static_cast<unsigned>(connection.kernelSide.surplus), connection.kernelSide.peerEnded ? 1 : 0, connection.kernelSide.kernelFailed ? 1 : 0);
		}
	}

	return AllDone(connections);
}


// The sockets of the kernel: a listener on the kernel's address, and the accepted connection, which is non-blocking.
inline int OpenKernelListener(uint16 port, int receiveBuffer) {
	int descriptor = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
	if (descriptor < 0) {
		return -1;
	}

	int reuse = 1;
	static_cast<void>(setsockopt(descriptor, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)));
	if (receiveBuffer > 0) {
		static_cast<void>(setsockopt(descriptor, SOL_SOCKET, SO_RCVBUF, &receiveBuffer, sizeof(receiveBuffer)));
	}

	sockaddr_in local = ToSockaddr(kernelAddress, port);
	if (bind(descriptor, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) < 0 || listen(descriptor, 8) < 0) {
		close(descriptor);
		return -1;
	}

	return descriptor;
}


// Accepts one connection without blocking, with its peer written to peer. -1 when none waits.
inline int AcceptNow(int listener, Endpoint& peer) {
	sockaddr_in remote{};
	socklen_t length = sizeof(remote);
	int accepted = accept4(listener, reinterpret_cast<sockaddr*>(&remote), &length, SOCK_NONBLOCK);
	if (accepted >= 0) {
		peer = FromSockaddr(remote);
	}

	return accepted;
}


// The kernel's view of a connection, from TCP_INFO. False when the kernel refuses the call.
inline bool KernelTcpInfo(int descriptor, tcp_info& info) {
	socklen_t length = sizeof(info);
	return getsockopt(descriptor, IPPROTO_TCP, TCP_INFO, &info, &length) == 0;
}


// The stack's view of a connection. The status of a stale handle is notExist, and the test reports it as a failed check.
inline TcpStatus StatusOrFail(const TapTcpInterface& stack, TcpSocket socket) {
	Result<TcpStatus> status = stack.StatusOf(socket);
	VHAL_CHECK(status.IsOk());
	if (status.IsErr()) {
		return TcpStatus{};
	}

	return status.Value();
}


// Sets the address of the stack, as every case needs it.
inline void Address(TapTcpInterface& stack) {
	VHAL_CHECK_EQ(stack.SetAddress(ourAddress, netmask24, Ipv4Address()), ResultStatus::ok);
}


// Connects our stack to the kernel's listener and takes the connection on the kernel side. Returns the kernel's descriptor, or -1 when the
// connection fails or does not stand within the limit. The handle is written to socket.
inline int ConnectToKernel(TapTcpInterface& stack, int listener, const TcpSocketSettings& settings, TcpSocket& socket) {
	Result<TcpSocket> opened = stack.ConnectTcp(Endpoint{ kernelAddress, kernelTcpPort }, settings);
	VHAL_CHECK(opened.IsOk());
	if (opened.IsErr()) {
		return -1;
	}

	socket = opened.Value();
	int accepted = -1;
	uint32 start = MonotonicMs();
	while (!Expired(start, eventLimitMs)) {
		stack.Poll();
		if (accepted < 0) {
			Endpoint peer{};
			accepted = AcceptNow(listener, peer);
		}

		TcpStatus status = StatusOrFail(stack, socket);
		if (accepted >= 0 && status.state == TcpState::established) {
			return accepted;
		}

		if (status.error != ResultStatus::ok || status.state == TcpState::closed) {
			break;
		}

		Pause();
	}

	if (accepted >= 0) {
		close(accepted);
	}

	VHAL_CHECK(false);
	return -1;
}


// Polls the stack and reads what waits, until the stack reports an end, an error or the limit. Returns that status, or timeout at the limit.
// A byte that arrives where none is expected is returned as ok, so the caller's check fails on it.
inline ResultStatus WaitForEnd(TapTcpInterface& stack, TcpSocket socket) {
	std::array<uint8, 64> scratch{};
	uint32 start = MonotonicMs();
	while (!Expired(start, eventLimitMs)) {
		stack.Poll();
		Result<uint32> received = stack.ReceiveTcp(socket, scratch);
		if (received.IsOk()) {
			return ResultStatus::ok;
		}

		if (received.Error() != ResultStatus::timeout) {
			return received.Error();
		}

		Pause();
	}

	return ResultStatus::timeout;
}


// Polls the stack for limitMs, with no data of its own. The stack answers what the device brings in the meantime.
inline void Settle(TapTcpInterface& stack, uint32 limitMs) {
	uint32 start = MonotonicMs();
	while (!Expired(start, limitMs)) {
		stack.Poll();
		Pause();
	}
}


// Closes the handle and settles the stack for drainMs, so that the kernel's FIN and our acknowledgment of it go through before the stack is
// destroyed. Otherwise the kernel repeats its FIN on the device, and the next stack that the program builds answers it with a reset, which
// would be counted in the segments of that stack.
inline ResultStatus CloseAndDrain(TapTcpInterface& stack, TcpSocket socket) {
	ResultStatus status = stack.CloseTcp(socket);
	Settle(stack, drainMs);
	return status;
}


// Polls the stack until the connection has an error or is closed, and returns its status. At the limit the status of an open connection without
// an error comes back, and the caller's checks report it.
inline TcpStatus WaitForFailure(TapTcpInterface& stack, TcpSocket socket) {
	uint32 start = MonotonicMs();
	TcpStatus status = StatusOrFail(stack, socket);
	while (status.error == ResultStatus::ok && status.state != TcpState::closed && !Expired(start, eventLimitMs)) {
		stack.Poll();
		Pause();
		status = StatusOrFail(stack, socket);
	}

	return status;
}


// Waits until the kernel's end has taken the end of the stream, the FIN of ours. The stack is polled while it waits.
inline bool WaitForKernelEnd(TapTcpInterface& stack, int kernel, Flow& flow) {
	uint32 start = MonotonicMs();
	while (!flow.peerEnded && !flow.kernelFailed && !Expired(start, eventLimitMs)) {
		stack.Poll();
		StepKernel(kernel, flow);
		Pause();
	}

	return flow.peerEnded;
}


// The kernel's view of the wire after a clean transfer: the segments carry 1460 bytes each way, and the kernel retransmitted none.
inline void CheckCleanWire(int kernel, const TapTcpInterface& stack) {
	tcp_info info{};
	VHAL_CHECK(KernelTcpInfo(kernel, info));
	VHAL_CHECK_EQ(info.tcpi_snd_mss, kernelMss);
	VHAL_CHECK_EQ(info.tcpi_rcv_mss, kernelMss);
	VHAL_CHECK_EQ(info.tcpi_total_retrans, 0U);
	VHAL_CHECK_EQ(stack.GetTcpStatistics().segmentsRetransmitted, 0U);
}


// Our client and the kernel server send 1 MB each way at the same time. The bytes of each way are identical. Then the kernel closes first:
// we read the end of the stream, and close. On the clean run the wire is checked, and the time and the rate of the transfer are printed.
inline void BulkKernelClosesFirst(const char* tapName, bool faulty) {
	CaseRig rig(faulty);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	static Payloads payloads;
	FillPosition(payloads.ourOut, 0x13U);
	FillPosition(payloads.kernelOut, 0x77U);
	Connection connection;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, connection.socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	connection.kernel = kernel;
	connection.ours.toSend = payloads.ourOut;
	connection.ours.toTake = payloads.ourIn;
	connection.kernelSide.toSend = payloads.kernelOut;
	connection.kernelSide.toTake = payloads.kernelIn;
	uint32 started = MonotonicMs();
	bool complete = RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs);
	uint32 elapsed = MonotonicMs() - started;
	VHAL_CHECK(complete);
	VHAL_CHECK(connection.ours.stopped == ResultStatus::ok);
	VHAL_CHECK(!connection.kernelSide.kernelFailed);
	VHAL_CHECK(SameBytes(payloads.kernelIn, payloads.ourOut));
	VHAL_CHECK(SameBytes(payloads.ourIn, payloads.kernelOut));
	if (!faulty) {
		double mbit = static_cast<double>(bulkBytes) * 8.0 / (static_cast<double>(elapsed > 0U ? elapsed : 1U) * 1000.0);
		std::printf("TestTapTcpInterop: 1 MB each way in %u ms, %.1f Mbit/s per way (information)\n", static_cast<unsigned>(elapsed), mbit);
		CheckCleanWire(kernel, stack);
	}

	CheckFaultsFired(rig, true);
	close(kernel);
	VHAL_CHECK_EQ(WaitForEnd(stack, connection.socket), ResultStatus::connectionClosed);
	VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
}


// The same transfer, but our close comes first: the kernel reads the end of our stream, and then it closes. Our side reads the whole of the
// kernel's stream before our close, since a closed handle cannot be read.
inline void BulkWeCloseFirst(const char* tapName, bool faulty) {
	CaseRig rig(faulty);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	static Payloads payloads;
	FillPosition(payloads.ourOut, 0x29U);
	FillPosition(payloads.kernelOut, 0x5BU);
	Connection connection;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, connection.socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	connection.kernel = kernel;
	connection.ours.toSend = payloads.ourOut;
	connection.ours.toTake = payloads.ourIn;
	connection.kernelSide.toSend = payloads.kernelOut;
	connection.kernelSide.toTake = payloads.kernelIn;
	VHAL_CHECK(RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs));
	VHAL_CHECK(connection.ours.stopped == ResultStatus::ok);
	VHAL_CHECK(SameBytes(payloads.kernelIn, payloads.ourOut));
	VHAL_CHECK(SameBytes(payloads.ourIn, payloads.kernelOut));
	VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
	VHAL_CHECK(WaitForKernelEnd(stack, kernel, connection.kernelSide));
	VHAL_CHECK_EQ(connection.kernelSide.surplus, 0U);
	CheckFaultsFired(rig, true);
	close(kernel);
}


// Half close, our side first: ShutdownTcp sends our FIN, and the kernel still sends 100 KB, which we take all. Then the kernel shuts its write
// side, and our next read is the end of its stream. Our send is refused after the shutdown.
inline void HalfClosedWeFirst(const char* tapName, bool faulty) {
	CaseRig rig(faulty);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	static Payloads payloads;
	FillPosition(payloads.kernelOut, 0x41U);
	Connection connection;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, connection.socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	connection.kernel = kernel;
	connection.kernelSide.toSend = std::span<const uint8>(payloads.kernelOut).first(smallBytes);
	connection.kernelSide.shutdownWhenSent = true;
	connection.ours.toTake = std::span<uint8>(payloads.ourIn).first(smallBytes);
	VHAL_CHECK_EQ(stack.ShutdownTcp(connection.socket), ResultStatus::ok);
	Result<uint32> refused = stack.SendTcp(connection.socket, std::span<const uint8>(payloads.ourOut).first(1U));
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK(refused.IsErr() && refused.Error() == ResultStatus::connectionClosed);
	VHAL_CHECK(RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs));
	VHAL_CHECK(connection.ours.stopped == ResultStatus::ok);
	VHAL_CHECK(SameBytes(std::span<const uint8>(payloads.ourIn).first(smallBytes), std::span<const uint8>(payloads.kernelOut).first(smallBytes)));
	VHAL_CHECK(WaitForKernelEnd(stack, kernel, connection.kernelSide));
	VHAL_CHECK_EQ(WaitForEnd(stack, connection.socket), ResultStatus::connectionClosed);
	CheckFaultsFired(rig, false);
	close(kernel);
	VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
}


// Half close, the kernel's side first: the kernel shuts its write side, and our read gives the end of its stream. Then we send 100 KB, which
// the kernel takes all, and our shutdown ends our stream, which the kernel reads as its end of file.
inline void HalfClosedKernelFirst(const char* tapName, bool faulty) {
	CaseRig rig(faulty);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	static Payloads payloads;
	FillPosition(payloads.ourOut, 0x6DU);
	Connection connection;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, connection.socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	connection.kernel = kernel;
	VHAL_CHECK(shutdown(kernel, SHUT_WR) == 0);
	connection.kernelSide.writeShutDown = true;
	VHAL_CHECK_EQ(WaitForEnd(stack, connection.socket), ResultStatus::connectionClosed);
	connection.ours.toSend = std::span<const uint8>(payloads.ourOut).first(smallBytes);
	connection.kernelSide.toTake = std::span<uint8>(payloads.kernelIn).first(smallBytes);
	VHAL_CHECK(RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs));
	VHAL_CHECK(connection.ours.stopped == ResultStatus::ok);
	VHAL_CHECK(SameBytes(std::span<const uint8>(payloads.kernelIn).first(smallBytes), std::span<const uint8>(payloads.ourOut).first(smallBytes)));
	VHAL_CHECK_EQ(stack.ShutdownTcp(connection.socket), ResultStatus::ok);
	VHAL_CHECK(WaitForKernelEnd(stack, kernel, connection.kernelSide));
	CheckFaultsFired(rig, false);
	close(kernel);
	VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
}


// The kernel resets the connection (SO_LINGER with 0 and close): our read gives connectionReset, and the status keeps it.
inline void KernelResetGivesConnectionReset(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	TcpSocket socket;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	linger lingerOff{};
	lingerOff.l_onoff = 1;
	lingerOff.l_linger = 0;
	VHAL_CHECK(setsockopt(kernel, SOL_SOCKET, SO_LINGER, &lingerOff, sizeof(lingerOff)) == 0);
	close(kernel);
	VHAL_CHECK_EQ(WaitForEnd(stack, socket), ResultStatus::connectionReset);
	VHAL_CHECK_EQ(StatusOrFail(stack, socket).error, ResultStatus::connectionReset);
	VHAL_CHECK_EQ(stack.CloseTcp(socket), ResultStatus::ok);
}


// Our connect to a port that no kernel socket holds: the kernel answers with a reset, and the connection fails with connectionRefused. The
// status keeps the error until the handle is closed, and the connection is closed.
inline void ClosedKernelPortIsRefused(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Result<TcpSocket> opened = stack.ConnectTcp(Endpoint{ kernelAddress, closedKernelTcpPort });
	VHAL_CHECK(opened.IsOk());
	if (opened.IsErr()) {
		return;
	}

	TcpStatus status = WaitForFailure(stack, opened.Value());
	VHAL_CHECK_EQ(status.error, ResultStatus::connectionRefused);
	VHAL_CHECK(status.state == TcpState::closed);
	VHAL_CHECK_EQ(WaitForEnd(stack, opened.Value()), ResultStatus::connectionRefused);
	VHAL_CHECK_EQ(stack.CloseTcp(opened.Value()), ResultStatus::ok);
}


// The kernel connects to a port of ours that no connection holds: the kernel gets ECONNREFUSED at once, which is within two seconds here, and
// our stack has sent one reset.
inline void KernelToOurClosedPortRefused(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int client = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
	VHAL_CHECK(client >= 0);
	if (client < 0) {
		return;
	}

	sockaddr_in target = ToSockaddr(ourAddress, ourClosedTcpPort);
	uint32 start = MonotonicMs();
	int refusedError = 0;
	bool failedAtOnce = connect(client, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) < 0;
	if (failedAtOnce && errno == ECONNREFUSED) {
		refusedError = ECONNREFUSED;
	} else if (failedAtOnce && errno == EINPROGRESS) {
		while (!Expired(start, eventLimitMs) && refusedError == 0) {
			stack.Poll();
			int error = 0;
			socklen_t length = sizeof(error);
			VHAL_CHECK(getsockopt(client, SOL_SOCKET, SO_ERROR, &error, &length) == 0);
			if (error != 0) {
				refusedError = error;
			}

			Pause();
		}
	}

	uint32 elapsed = MonotonicMs() - start;
	VHAL_CHECK_EQ(refusedError, ECONNREFUSED);
	VHAL_CHECK(elapsed < 2000U);
	VHAL_CHECK(stack.GetTcpStatistics().resetsSent >= 1U);
	close(client);
}


// A kernel server with the smallest receive buffer does not read for three seconds, while we send 200 KB. Our send stops at a zero window with
// no error: our ring fills and the kernel's buffer stays small. Then the kernel reads, and all of the data arrives.
inline void ZeroWindowThenAllData(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 1);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	static Payloads payloads;
	FillPosition(payloads.ourOut, 0x0FU);
	Connection connection;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, connection.socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	connection.kernel = kernel;
	connection.ours.toSend = std::span<const uint8>(payloads.ourOut).first(stallBytes);
	connection.kernelSide.toTake = std::span<uint8>(payloads.kernelIn).first(stallBytes);
	uint32 start = MonotonicMs();
	while (!Expired(start, stallMs)) {
		stack.Poll();
		StepOurs(stack, connection.socket, connection.ours);
		stack.Poll();
		Pause();
	}

	TcpStatus stalled = StatusOrFail(stack, connection.socket);
	VHAL_CHECK(stalled.error == ResultStatus::ok);
	VHAL_CHECK(stalled.state == TcpState::established);
	VHAL_CHECK_EQ(stalled.writable, 0U);
	VHAL_CHECK(connection.ours.sent < stallBytes);
	int unread = 0;
	VHAL_CHECK(ioctl(kernel, FIONREAD, &unread) == 0);
	VHAL_CHECK(unread < 8192);
	VHAL_CHECK(RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs));
	VHAL_CHECK(connection.ours.stopped == ResultStatus::ok);
	VHAL_CHECK(SameBytes(std::span<const uint8>(payloads.kernelIn).first(stallBytes), std::span<const uint8>(payloads.ourOut).first(stallBytes)));
	close(kernel);
	VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
}


// We do not read for three seconds while the kernel sends 200 KB. Our window closes: the ring fills and the kernel keeps unacknowledged bytes.
// Then we read, the window opens again, and all of the data arrives.
inline void ReceiveWindowClosesAndOpens(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	static Payloads payloads;
	FillPosition(payloads.kernelOut, 0xB7U);
	Connection connection;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, connection.socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	connection.kernel = kernel;
	connection.kernelSide.toSend = std::span<const uint8>(payloads.kernelOut).first(stallBytes);
	connection.ours.toTake = std::span<uint8>(payloads.ourIn).first(stallBytes);
	uint32 start = MonotonicMs();
	while (!Expired(start, stallMs)) {
		stack.Poll();
		StepKernel(kernel, connection.kernelSide);
		stack.Poll();
		Pause();
	}

	TcpStatus stalled = StatusOrFail(stack, connection.socket);
	VHAL_CHECK(stalled.error == ResultStatus::ok);
	VHAL_CHECK(stalled.readable >= ringBytes / 2U);
	VHAL_CHECK(connection.kernelSide.sent < stallBytes);
	int unacknowledged = 0;
	VHAL_CHECK(ioctl(kernel, SIOCOUTQ, &unacknowledged) == 0);
	VHAL_CHECK(unacknowledged > 0);
	VHAL_CHECK(RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs));
	VHAL_CHECK(connection.ours.stopped == ResultStatus::ok);
	VHAL_CHECK(SameBytes(std::span<const uint8>(payloads.ourIn).first(stallBytes), std::span<const uint8>(payloads.kernelOut).first(stallBytes)));
	close(kernel);
	VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
}


// Four connections at once from our stack to one kernel listener, 100 KB each way on each, through the one listener. Each connection's bytes
// are its own, and the kernel's bytes for it arrive whole.
inline void FourConnectionsAtOnce(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	static Payloads payloads;
	std::array<Connection, 4> connections{};
	for (std::size_t index = 0U; index < connections.size(); index++) {
		FillPosition(SliceOf(payloads.ourOut, index), static_cast<uint32>(0x21U + index));
		FillPosition(SliceOf(payloads.kernelOut, index), static_cast<uint32>(0x31U + index));
		Result<TcpSocket> opened = stack.ConnectTcp(Endpoint{ kernelAddress, kernelTcpPort });
		VHAL_CHECK(opened.IsOk());
		if (opened.IsErr()) {
			close(listener);
			return;
		}

		connections[index].socket = opened.Value();
	}

	std::array<int, 4> accepted{ -1, -1, -1, -1 };
	std::array<uint16, 4> acceptedPorts{};
	std::size_t count = 0U;
	uint32 start = MonotonicMs();
	while (count < connections.size() && !Expired(start, eventLimitMs)) {
		stack.Poll();
		Endpoint peer{};
		int descriptor = AcceptNow(listener, peer);
		if (descriptor >= 0) {
			accepted[count] = descriptor;
			acceptedPorts[count] = peer.port;
			count++;
		}

		Pause();
	}

	close(listener);
	VHAL_CHECK_EQ(count, connections.size());
	if (count != connections.size()) {
		return;
	}

	for (std::size_t index = 0U; index < connections.size(); index++) {
		TcpStatus status = StatusOrFail(stack, connections[index].socket);
		std::size_t match = connections.size();
		for (std::size_t other = 0U; other < accepted.size(); other++) {
			if (acceptedPorts[other] == status.localPort) {
				match = other;
			}
		}

		VHAL_CHECK(match < connections.size());
		if (match == connections.size()) {
			return;
		}

		connections[index].kernel = accepted[match];
		connections[index].ours.toSend = SliceOf(payloads.ourOut, index);
		connections[index].ours.toTake = SliceOf(payloads.ourIn, index);
		connections[index].kernelSide.toSend = SliceOf(payloads.kernelOut, index);
		connections[index].kernelSide.toTake = SliceOf(payloads.kernelIn, index);
	}

	VHAL_CHECK(RunExchange(stack, connections, transferLimitMs));
	for (std::size_t index = 0U; index < connections.size(); index++) {
		VHAL_CHECK(connections[index].ours.stopped == ResultStatus::ok);
		VHAL_CHECK(SameBytes(SliceOf(payloads.kernelIn, index), SliceOf(payloads.ourOut, index)));
		VHAL_CHECK(SameBytes(SliceOf(payloads.ourIn, index), SliceOf(payloads.kernelOut, index)));
		close(connections[index].kernel);
		VHAL_CHECK_EQ(stack.CloseTcp(connections[index].socket), ResultStatus::ok);
	}
}


// AbortTcp sends a reset at once: the kernel's next read is ECONNRESET, and our handle is stale.
inline void AbortResetsKernel(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	TcpSocket socket;
	int kernel = ConnectToKernel(stack, listener, TcpSocketSettings{}, socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	VHAL_CHECK_EQ(stack.AbortTcp(socket), ResultStatus::ok);
	std::array<uint8, 16> buffer{};
	int error = 0;
	uint32 start = MonotonicMs();
	while (!Expired(start, eventLimitMs) && error == 0) {
		stack.Poll();
		ssize_t received = recv(kernel, buffer.data(), buffer.size(), 0);
		if (received < 0 && errno != EAGAIN) {
			error = errno;
		}

		Pause();
	}

	VHAL_CHECK_EQ(error, ECONNRESET);
	VHAL_CHECK(stack.StatusOf(socket).IsErr());
	VHAL_CHECK(stack.StatusOf(socket).IsErr() && stack.StatusOf(socket).Error() == ResultStatus::notExist);
	close(kernel);
}


// The segments of a stream of 1000 writes of 10 bytes, in groups of ten every ten milliseconds, with the Nagle algorithm on and off. The bytes
// arrive complete and in order. The kernel acknowledges a segment within microseconds, so the writes of a group come without a poll between
// them: the stack then reads no acknowledgment while the group is written, and Nagle holds all of the group but its first write.
inline uint32 WriteSmallRecords(const char* tapName, bool noDelay) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return 0U;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Settle(stack, quietMs);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return 0U;
	}

	static Payloads payloads;
	constexpr std::size_t records = 1000U;
	constexpr std::size_t recordBytes = 10U;
	constexpr std::size_t groupRecords = 10U;
	FillPosition(std::span<uint8>(payloads.ourOut).first(records * recordBytes), 0x4EU);
	TcpSocketSettings settings;
	settings.noDelay = noDelay;
	TcpSocket socket;
	int kernel = ConnectToKernel(stack, listener, settings, socket);
	close(listener);
	if (kernel < 0) {
		return 0U;
	}

	TcpStatistics beforeRecords = stack.GetTcpStatistics();
	uint32 before = beforeRecords.segmentsSent;
	Flow kernelSide;
	kernelSide.toTake = std::span<uint8>(payloads.kernelIn).first(records * recordBytes);
	std::size_t written = 0U;
	uint32 start = MonotonicMs();
	bool accepting = true;
	while (accepting && !Expired(start, transferLimitMs) && (written < records || !kernelSide.TakeDone())) {
		stack.Poll();
		StepKernel(kernel, kernelSide);
		bool groupDue = written < records && MonotonicMs() - start >= written;
		for (std::size_t inGroup = 0U; groupDue && accepting && inGroup < groupRecords; inGroup++) {
			Result<uint32> accepted = stack.SendTcp(socket, std::span<const uint8>(payloads.ourOut).subspan(written * recordBytes, recordBytes));
			accepting = accepted.IsOk() && accepted.Value() == recordBytes;
			VHAL_CHECK(accepting);
			if (accepting) {
				written++;
			}
		}

		stack.Poll();
		Pause();
	}

	uint32 segments = stack.GetTcpStatistics().segmentsSent - before;
	tcp_info info{};
	VHAL_CHECK(KernelTcpInfo(kernel, info));
	std::printf("TestTapTcpInterop: records: %u segments sent, %u resets sent, %u of the segments retransmitted by us, %u by the kernel (information)\n",
		static_cast<unsigned>(segments),
		static_cast<unsigned>(stack.GetTcpStatistics().resetsSent - beforeRecords.resetsSent),
		static_cast<unsigned>(stack.GetTcpStatistics().segmentsRetransmitted),
		static_cast<unsigned>(info.tcpi_total_retrans));
	VHAL_CHECK_EQ(written, records);
	VHAL_CHECK(kernelSide.TakeDone());
	VHAL_CHECK(SameBytes(std::span<const uint8>(payloads.kernelIn).first(records * recordBytes), std::span<const uint8>(payloads.ourOut).first(records * recordBytes)));
	VHAL_CHECK_EQ(kernelSide.surplus, 0U);
	close(kernel);
	VHAL_CHECK_EQ(CloseAndDrain(stack, socket), ResultStatus::ok);
	return segments;
}


// The two counts of the records: without Nagle at least one segment for each write, and with it less than half of that, since a group of ten
// writes needs two segments.
inline void NoDelayOnAndOff(const char* tapName) {
	uint32 withNagle = WriteSmallRecords(tapName, false);
	uint32 withoutNagle = WriteSmallRecords(tapName, true);
	std::printf("TestTapTcpInterop: 1000 records of 10 bytes: %u segments with Nagle, %u without (information)\n",
		static_cast<unsigned>(withNagle), static_cast<unsigned>(withoutNagle));
	VHAL_CHECK(withNagle > 0U);
	VHAL_CHECK(withoutNagle >= 1000U);
	VHAL_CHECK(withNagle * 2U < withoutNagle);
}


// Keep-alive at 200 ms: an idle connection stays up for two seconds, and the kernel answers the probe, which we see as a received segment while
// nobody sends data. The kernel's own view is still established.
inline void KeepAliveAnswered(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Settle(stack, quietMs);
	int listener = OpenKernelListener(kernelTcpPort, 0);
	VHAL_CHECK(listener >= 0);
	if (listener < 0) {
		return;
	}

	TcpSocketSettings settings;
	settings.keepAliveMs = 200U;
	TcpSocket socket;
	int kernel = ConnectToKernel(stack, listener, settings, socket);
	close(listener);
	if (kernel < 0) {
		return;
	}

	TcpStatistics before = stack.GetTcpStatistics();
	uint32 start = MonotonicMs();
	while (!Expired(start, 2000U)) {
		stack.Poll();
		Pause();
	}

	TcpStatistics after = stack.GetTcpStatistics();
	VHAL_CHECK(after.segmentsSent > before.segmentsSent);
	VHAL_CHECK(after.segmentsReceived > before.segmentsReceived);
	TcpStatus status = StatusOrFail(stack, socket);
	VHAL_CHECK(status.state == TcpState::established);
	VHAL_CHECK_EQ(status.error, ResultStatus::ok);
	tcp_info info{};
	VHAL_CHECK(KernelTcpInfo(kernel, info));
	VHAL_CHECK_EQ(info.tcpi_state, static_cast<uint8>(TCP_ESTABLISHED));
	close(kernel);
	VHAL_CHECK_EQ(stack.CloseTcp(socket), ResultStatus::ok);
}


// Prints the time that one case took, for information.
inline void ReportTime(const char* name, uint32 started) {
	std::printf("TestTapTcpInterop: %s took %u ms (information)\n", name, static_cast<unsigned>(MonotonicMs() - started));
}


// Every case, the clean ones first and then the first three again through the FaultLink.
// A non-blocking client of the kernel towards our listener. The connect is started, and KernelConnectState tells when it stands.
inline int StartKernelClient(uint16 port) {
	int descriptor = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
	if (descriptor < 0) {
		return -1;
	}

	sockaddr_in remote = ToSockaddr(ourAddress, port);
	static_cast<void>(connect(descriptor, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)));
	return descriptor;
}


// 1 when the kernel client stands, -1 when its connect failed, and 0 while it waits.
inline int KernelConnectState(int descriptor) {
	int error = 0;
	socklen_t length = sizeof(error);
	if (getsockopt(descriptor, SOL_SOCKET, SO_ERROR, &error, &length) != 0 || error != 0) {
		return -1;
	}

	sockaddr_in peer{};
	socklen_t size = sizeof(peer);
	return getpeername(descriptor, reinterpret_cast<sockaddr*>(&peer), &size) == 0 ? 1 : 0;
}


// Polls the stack until the kernel client stands, so that its handshake with our listener is done or has failed. True when it stands.
inline bool WaitForKernelClient(TapTcpInterface& stack, int kernel) {
	uint32 start = MonotonicMs();
	while (!Expired(start, eventLimitMs)) {
		stack.Poll();
		int state = KernelConnectState(kernel);
		if (state != 0) {
			return state > 0;
		}

		Pause();
	}

	return false;
}


// Polls the stack until AcceptTcp hands out a connection of the listener. The handle is invalid at the limit, and the check reports it.
inline TcpSocket AcceptFromClient(TapTcpInterface& stack, TcpListener listener) {
	uint32 start = MonotonicMs();
	while (!Expired(start, eventLimitMs)) {
		stack.Poll();
		Result<TcpSocket> accepted = stack.AcceptTcp(listener);
		if (accepted.IsOk()) {
			return accepted.Value();
		}

		VHAL_CHECK_EQ(accepted.Error(), ResultStatus::timeout);
		Pause();
	}

	VHAL_CHECK(false);
	return TcpSocket{};
}


// Closes a kernel socket with SO_LINGER of zero, which sends a RST in place of the FIN.
inline void ResetKernelSocket(int descriptor) {
	linger lingerOption{};
	lingerOption.l_onoff = 1;
	lingerOption.l_linger = 0;
	static_cast<void>(setsockopt(descriptor, SOL_SOCKET, SO_LINGER, &lingerOption, sizeof(lingerOption)));
	close(descriptor);
}


// The kernel is the client: it connects to our listener, and 1 MB goes each way as in the bulk case with the kernel as the server. Then either side
// closes first: the kernel (we read the end of its stream, and close), or we do (the kernel reads the end of ours, and closes).
inline void KernelClientBulk(const char* tapName, bool kernelClosesFirst) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Result<TcpListener> listener = stack.ListenTcp(ourListenTcpPort);
	VHAL_CHECK(listener.IsOk());
	if (listener.IsErr()) {
		return;
	}

	static Payloads payloads;
	FillPosition(payloads.ourOut, 0x31U);
	FillPosition(payloads.kernelOut, 0x95U);
	int kernel = StartKernelClient(ourListenTcpPort);
	VHAL_CHECK(kernel >= 0 && WaitForKernelClient(stack, kernel));
	if (kernel < 0) {
		return;
	}

	Connection connection;
	connection.kernel = kernel;
	connection.socket = AcceptFromClient(stack, listener.Value());
	connection.ours.toSend = payloads.ourOut;
	connection.ours.toTake = payloads.ourIn;
	connection.kernelSide.toSend = payloads.kernelOut;
	connection.kernelSide.toTake = payloads.kernelIn;
	uint32 started = MonotonicMs();
	bool complete = RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs);
	uint32 elapsed = MonotonicMs() - started;
	VHAL_CHECK(complete);
	VHAL_CHECK(connection.ours.stopped == ResultStatus::ok);
	VHAL_CHECK(!connection.kernelSide.kernelFailed);
	VHAL_CHECK(SameBytes(payloads.kernelIn, payloads.ourOut));
	VHAL_CHECK(SameBytes(payloads.ourIn, payloads.kernelOut));
	double mbit = static_cast<double>(bulkBytes) * 8.0 / (static_cast<double>(elapsed > 0U ? elapsed : 1U) * 1000.0);
	std::printf("TestTapTcpInterop: kernel client, 1 MB each way in %u ms, %.1f Mbit/s per way (information)\n", static_cast<unsigned>(elapsed), mbit);
	CheckCleanWire(kernel, stack);
	if (kernelClosesFirst) {
		close(kernel);
		VHAL_CHECK_EQ(WaitForEnd(stack, connection.socket), ResultStatus::connectionClosed);
		VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
	} else {
		VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
		VHAL_CHECK(WaitForKernelEnd(stack, kernel, connection.kernelSide));
		close(kernel);
	}

	VHAL_CHECK_EQ(stack.GetTcpStatistics().connectionsAccepted, 1U);
	VHAL_CHECK_EQ(stack.CloseTcpListener(listener.Value()), ResultStatus::ok);
}


// The kernel client resets. A connection that we accepted fails with connectionReset. A connection that the kernel resets before we accept it
// is never handed out: AcceptTcp times out, and the slot of the connection is free.
inline void KernelClientResets(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Result<TcpListener> listener = stack.ListenTcp(ourListenTcpPort);
	VHAL_CHECK(listener.IsOk());
	if (listener.IsErr()) {
		return;
	}

	int kernel = StartKernelClient(ourListenTcpPort);
	VHAL_CHECK(kernel >= 0 && WaitForKernelClient(stack, kernel));
	if (kernel < 0) {
		return;
	}

	TcpSocket socket = AcceptFromClient(stack, listener.Value());
	ResetKernelSocket(kernel);
	TcpStatus status = WaitForFailure(stack, socket);
	VHAL_CHECK(status.error == ResultStatus::connectionReset);
	VHAL_CHECK_EQ(stack.CloseTcp(socket), ResultStatus::ok);

	int pending = StartKernelClient(ourListenTcpPort);
	VHAL_CHECK(pending >= 0 && WaitForKernelClient(stack, pending));
	if (pending < 0) {
		return;
	}

	ResetKernelSocket(pending);
	Settle(stack, drainMs);
	Result<TcpSocket> none = stack.AcceptTcp(listener.Value());
	VHAL_CHECK(none.IsErr());
	if (none.IsErr()) {
		VHAL_CHECK_EQ(none.Error(), ResultStatus::timeout);
	}

	VHAL_CHECK_EQ(stack.GetTcpStatistics().connectionsAccepted, 1U);
	VHAL_CHECK_EQ(stack.CloseTcpListener(listener.Value()), ResultStatus::ok);
}


// Ten kernel clients, one after another. Each one connects, takes 1 KB each way, and closes first: we read the end of its stream and close, so
// each connection is accepted and ends, and the statistics count the ten.
inline void TenKernelClientsOneAfterAnother(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Result<TcpListener> listener = stack.ListenTcp(ourListenTcpPort);
	VHAL_CHECK(listener.IsOk());
	if (listener.IsErr()) {
		return;
	}

	for (std::size_t round = 0U; round < clientCount; round++) {
		std::array<uint8, 1024U> ourOut{};
		std::array<uint8, 1024U> kernelOut{};
		std::array<uint8, 1024U> ourIn{};
		std::array<uint8, 1024U> kernelIn{};
		FillPosition(ourOut, static_cast<uint32>(2U * round + 1U));
		FillPosition(kernelOut, static_cast<uint32>(2U * round + 2U));
		int kernel = StartKernelClient(ourListenTcpPort);
		VHAL_CHECK(kernel >= 0 && WaitForKernelClient(stack, kernel));
		if (kernel < 0) {
			return;
		}

		Connection connection;
		connection.kernel = kernel;
		connection.socket = AcceptFromClient(stack, listener.Value());
		connection.ours.toSend = ourOut;
		connection.ours.toTake = ourIn;
		connection.kernelSide.toSend = kernelOut;
		connection.kernelSide.toTake = kernelIn;
		bool complete = RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs);
		VHAL_CHECK(complete);
		VHAL_CHECK(SameBytes(kernelIn, ourOut));
		VHAL_CHECK(SameBytes(ourIn, kernelOut));
		close(kernel);
		VHAL_CHECK_EQ(WaitForEnd(stack, connection.socket), ResultStatus::connectionClosed);
		VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
	}

	VHAL_CHECK_EQ(stack.GetTcpStatistics().connectionsAccepted, static_cast<uint32>(clientCount));
	VHAL_CHECK_EQ(stack.CloseTcpListener(listener.Value()), ResultStatus::ok);
}


// More clients at once than the backlog of the listener, which is two: the stack takes the first two SYNs, and the others are dropped in silence.
// The kernel sends its SYN again after a second, so each client gets in later, while the stack accepts. The drops are counted.
inline void MoreClientsThanBacklog(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Result<TcpListener> listener = stack.ListenTcp(ourListenTcpPort);
	VHAL_CHECK(listener.IsOk());
	if (listener.IsErr()) {
		return;
	}

	std::array<int, burstClients> clients{};
	for (std::size_t index = 0U; index < burstClients; index++) {
		clients[index] = StartKernelClient(ourListenTcpPort);
		VHAL_CHECK(clients[index] >= 0);
	}

	std::array<TcpSocket, burstClients> accepted{};
	std::size_t count = 0U;
	uint32 start = MonotonicMs();
	while (count < burstClients && !Expired(start, transferLimitMs)) {
		stack.Poll();
		Result<TcpSocket> handle = stack.AcceptTcp(listener.Value());
		if (handle.IsOk()) {
			accepted[count] = handle.Value();
			count++;
		} else {
			VHAL_CHECK_EQ(handle.Error(), ResultStatus::timeout);
		}

		Pause();
	}

	VHAL_CHECK_EQ(count, burstClients);
	for (std::size_t index = 0U; index < burstClients; index++) {
		VHAL_CHECK_EQ(KernelConnectState(clients[index]), 1);
		close(clients[index]);
	}

	for (std::size_t index = 0U; index < count; index++) {
		VHAL_CHECK_EQ(WaitForEnd(stack, accepted[index]), ResultStatus::connectionClosed);
		VHAL_CHECK_EQ(stack.CloseTcp(accepted[index]), ResultStatus::ok);
	}

	VHAL_CHECK(stack.GetTcpStatistics().connectionsDropped > 0U);
	VHAL_CHECK_EQ(stack.GetTcpStatistics().connectionsAccepted, static_cast<uint32>(burstClients));
	VHAL_CHECK_EQ(stack.CloseTcpListener(listener.Value()), ResultStatus::ok);
}


// The kernel's local port of the reused-port case: every client binds it again, with SO_REUSEADDR, and connects to our listener.
inline constexpr uint16 reusedKernelTcpPort = 5301U;
inline constexpr std::size_t reusedRoundCount = 50U;
inline constexpr std::size_t reusedRoundBytes = 2048U;


// A kernel client from a fixed local port: SO_REUSEADDR and bind, then a connect to our listener. Returns -1 when the socket or the bind fails.
inline int StartKernelClientFromPort(uint16 localPort, uint16 port) {
	int descriptor = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
	if (descriptor < 0) {
		return -1;
	}

	int reuse = 1;
	static_cast<void>(setsockopt(descriptor, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)));
	sockaddr_in local = ToSockaddr(kernelAddress, localPort);
	if (bind(descriptor, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) < 0) {
		close(descriptor);
		return -1;
	}

	sockaddr_in remote = ToSockaddr(ourAddress, port);
	static_cast<void>(connect(descriptor, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)));
	return descriptor;
}


// RFC 9293 section 3.6.1 and RFC 6191 against the kernel: a kernel client connects from one local port, again and again, and our side closes first
// each time. Our TIME-WAIT entry of the four-tuple is reopened by the kernel's next SYN, which the stack answers with a SYN,ACK, and every round trip
// of data goes both ways, byte for byte.
inline void FiftyKernelClientsFromOnePort(const char* tapName) {
	CaseRig rig(false);
	if (!rig.Open(tapName)) {
		return;
	}

	TapTcpInterface stack(rig.Wire());
	Address(stack);
	Result<TcpListener> listener = stack.ListenTcp(ourListenTcpPort);
	VHAL_CHECK(listener.IsOk());
	if (listener.IsErr()) {
		return;
	}

	for (std::size_t round = 0U; round < reusedRoundCount; round++) {
		std::array<uint8, reusedRoundBytes> ourOut{};
		std::array<uint8, reusedRoundBytes> kernelOut{};
		std::array<uint8, reusedRoundBytes> ourIn{};
		std::array<uint8, reusedRoundBytes> kernelIn{};
		FillPosition(ourOut, static_cast<uint32>(2U * round + 1U));
		FillPosition(kernelOut, static_cast<uint32>(2U * round + 2U));
		int kernel = StartKernelClientFromPort(reusedKernelTcpPort, ourListenTcpPort);
		VHAL_CHECK(kernel >= 0 && WaitForKernelClient(stack, kernel));
		if (kernel < 0) {
			break;
		}

		Connection connection;
		connection.kernel = kernel;
		connection.socket = AcceptFromClient(stack, listener.Value());
		connection.ours.toSend = ourOut;
		connection.ours.toTake = ourIn;
		connection.kernelSide.toSend = kernelOut;
		connection.kernelSide.toTake = kernelIn;
		VHAL_CHECK(RunExchange(stack, std::span<Connection>(&connection, 1U), transferLimitMs));
		VHAL_CHECK(SameBytes(kernelIn, ourOut));
		VHAL_CHECK(SameBytes(ourIn, kernelOut));
		VHAL_CHECK_EQ(stack.CloseTcp(connection.socket), ResultStatus::ok);
		VHAL_CHECK(WaitForKernelEnd(stack, kernel, connection.kernelSide));
		close(kernel);

		// The kernel's socket is in LAST-ACK until our ACK of its FIN reaches it. A connect from the same port before that gives EADDRNOTAVAIL,
		// so the stack runs for a while after each close, and the next client binds the port once the kernel has the ACK.
		Settle(stack, drainMs);
	}

	VHAL_CHECK_EQ(stack.GetTcpStatistics().connectionsAccepted, static_cast<uint32>(reusedRoundCount));
	VHAL_CHECK_EQ(stack.CloseTcpListener(listener.Value()), ResultStatus::ok);
}


inline void RunTapTcp(const char* tapName) {
	uint32 started = MonotonicMs();
	BulkKernelClosesFirst(tapName, false);
	ReportTime("bulk, kernel closes first", started);
	started = MonotonicMs();
	BulkWeCloseFirst(tapName, false);
	ReportTime("bulk, we close first", started);
	started = MonotonicMs();
	HalfClosedWeFirst(tapName, false);
	HalfClosedKernelFirst(tapName, false);
	ReportTime("half close, both ways", started);
	started = MonotonicMs();
	KernelResetGivesConnectionReset(tapName);
	ClosedKernelPortIsRefused(tapName);
	KernelToOurClosedPortRefused(tapName);
	ReportTime("reset and refusals", started);
	started = MonotonicMs();
	ZeroWindowThenAllData(tapName);
	ReportTime("zero window, ours", started);
	started = MonotonicMs();
	ReceiveWindowClosesAndOpens(tapName);
	ReportTime("zero window, the kernel's", started);
	started = MonotonicMs();
	FourConnectionsAtOnce(tapName);
	ReportTime("four connections", started);
	started = MonotonicMs();
	AbortResetsKernel(tapName);
	ReportTime("abort", started);
	started = MonotonicMs();
	NoDelayOnAndOff(tapName);
	ReportTime("Nagle on and off", started);
	started = MonotonicMs();
	KeepAliveAnswered(tapName);
	ReportTime("keep-alive", started);
	started = MonotonicMs();
	KernelClientBulk(tapName, true);
	KernelClientBulk(tapName, false);
	ReportTime("kernel client, 1 MB each way", started);
	started = MonotonicMs();
	KernelClientResets(tapName);
	ReportTime("kernel client resets", started);
	started = MonotonicMs();
	TenKernelClientsOneAfterAnother(tapName);
	ReportTime("ten kernel clients", started);
	started = MonotonicMs();
	MoreClientsThanBacklog(tapName);
	ReportTime("more clients than the backlog", started);
	started = MonotonicMs();
	FiftyKernelClientsFromOnePort(tapName);
	ReportTime("fifty kernel clients from one port", started);
	started = MonotonicMs();
	BulkKernelClosesFirst(tapName, true);
	BulkWeCloseFirst(tapName, true);
	HalfClosedWeFirst(tapName, true);
	HalfClosedKernelFirst(tapName, true);
	ReportTime("the first three through the FaultLink", started);
}


} // namespace TapTcpInteropTest
#endif


int main() {
#ifdef __linux__
	return TapInteropTest::RunTapProgram("TestTapTcpInterop", &TapTcpInteropTest::RunTapTcp);
#else
	return TapInteropTest::RunTapProgram("TestTapTcpInterop", nullptr);
#endif
}
