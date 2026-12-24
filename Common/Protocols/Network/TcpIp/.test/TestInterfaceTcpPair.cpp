#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>


// Two interfaces with TCP on the two ends of one simulated wire. Each one opens to the other with a given local port, so the two SYNs cross:
// a simultaneous open (RFC 9293 section 3.5, figure 7). Then 20 KB go each way through the rings of 2048 bytes, and the connections close from
// each side (RFC 9293 section 3.6). The peers are both this module, so the test checks the transfer and the close, not the frames.
using namespace InterfaceTest;


inline constexpr std::size_t transferBytes = 20480U;
inline constexpr uint16 portA = 5001U;
inline constexpr uint16 portB = 5002U;


// One step of both interfaces: the sends that the rings accept, then both polls twice, so a frame that the other end answers is taken in the
// same step. Each end takes what the other one sent, in order, into its own buffer.
struct PairState {
	TcpIp::TcpSocket socketA;
	TcpIp::TcpSocket socketB;
	std::size_t sentA = 0U;
	std::size_t sentB = 0U;
	std::size_t receivedA = 0U;
	std::size_t receivedB = 0U;
	std::array<uint8, transferBytes> fromA{};
	std::array<uint8, transferBytes> fromB{};
	std::array<uint8, transferBytes> atA{};
	std::array<uint8, transferBytes> atB{};
};


template <typename HostType>
static void StepPair(HostType& a, HostType& b, PairState& state) {
	simulatedNowMs += 1U;
	if (state.sentA < transferBytes) {
		Result<uint32> accepted = a.SendTcp(state.socketA, std::span<const uint8>(state.fromA.data() + state.sentA, transferBytes - state.sentA));
		if (accepted.IsOk()) {
			state.sentA += accepted.Value();
		}
	}

	if (state.sentB < transferBytes) {
		Result<uint32> accepted = b.SendTcp(state.socketB, std::span<const uint8>(state.fromB.data() + state.sentB, transferBytes - state.sentB));
		if (accepted.IsOk()) {
			state.sentB += accepted.Value();
		}
	}

	a.Poll();
	b.Poll();
	a.Poll();
	b.Poll();

	std::array<uint8, 512> chunk{};
	Result<uint32> gotA = a.ReceiveTcp(state.socketA, chunk);
	if (gotA.IsOk()) {
		std::copy(chunk.begin(), chunk.begin() + gotA.Value(), state.atA.begin() + static_cast<std::ptrdiff_t>(state.receivedA));
		state.receivedA += gotA.Value();
	}

	Result<uint32> gotB = b.ReceiveTcp(state.socketB, chunk);
	if (gotB.IsOk()) {
		std::copy(chunk.begin(), chunk.begin() + gotB.Value(), state.atB.begin() + static_cast<std::ptrdiff_t>(state.receivedB));
		state.receivedB += gotB.Value();
	}
}


// The simultaneous open, the transfer both ways and the close from each side. The bytes of each direction arrive whole and in order.
static void SimultaneousOpenTransferAndClose() {
	simulatedNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	SimulatedLink::Connect(linkA, linkB);
	TcpInterfaceOneWithoutTimeWait a(linkA);
	TcpInterfaceOneWithoutTimeWait b(linkB);
	VHAL_CHECK_EQ(a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSocketSettings settingsA;
	settingsA.localPort = portA;
	TcpIp::TcpSocketSettings settingsB;
	settingsB.localPort = portB;
	PairState state;
	Result<TcpIp::TcpSocket> opened = a.ConnectTcp(Endpoint{ addressB, portB }, settingsA);
	VHAL_CHECK(opened.IsOk());
	state.socketA = opened.Value();
	opened = b.ConnectTcp(Endpoint{ addressA, portA }, settingsB);
	VHAL_CHECK(opened.IsOk());
	state.socketB = opened.Value();

	for (std::size_t index = 0U; index < transferBytes; index++) {
		state.fromA[index] = static_cast<uint8>(index * 7U + 3U);
		state.fromB[index] = static_cast<uint8>(index * 13U + 101U);
	}

	// The two SYNs cross, so both ends are in SYN-RECEIVED and then established; the rounds go on until the transfer is complete.
	for (std::size_t round = 0U; round < 4U; round++) {
		a.Poll();
		b.Poll();
	}

	Result<TcpIp::TcpStatus> statusA = a.StatusOf(state.socketA);
	Result<TcpIp::TcpStatus> statusB = b.StatusOf(state.socketB);
	VHAL_CHECK(statusA.IsOk());
	VHAL_CHECK(statusB.IsOk());
	VHAL_CHECK(statusA.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK(statusB.Value().state == TcpIp::TcpState::established);
	VHAL_CHECK_EQ(statusA.Value().peer.port, portB);
	VHAL_CHECK_EQ(statusB.Value().peer.port, portA);

	for (std::size_t round = 0U; round < 20000U && (state.receivedA < transferBytes || state.receivedB < transferBytes); round++) {
		StepPair(a, b, state);
	}

	VHAL_CHECK_EQ(state.receivedA, transferBytes);
	VHAL_CHECK_EQ(state.receivedB, transferBytes);
	VHAL_CHECK(state.atA == state.fromB);
	VHAL_CHECK(state.atB == state.fromA);

	// A closes first. B reads the end of the stream, then closes too: A's TIME-WAIT and B's LAST-ACK both end.
	VHAL_CHECK_EQ(a.CloseTcp(state.socketA), ResultStatus::ok);
	for (std::size_t round = 0U; round < 200U; round++) {
		StepPair(a, b, state);
	}

	std::array<uint8, 4> end{};
	Result<uint32> endOfStream = b.ReceiveTcp(state.socketB, end);
	VHAL_CHECK(endOfStream.IsErr());
	VHAL_CHECK_EQ(endOfStream.Error(), ResultStatus::connectionClosed);
	VHAL_CHECK_EQ(b.CloseTcp(state.socketB), ResultStatus::ok);
	for (std::size_t round = 0U; round < 200U; round++) {
		StepPair(a, b, state);
	}

	// Both connections are gone: B's slot is free at once, and A's slot after 2 MSL (60 seconds), since A closed first.
	Result<TcpIp::TcpSocket> againB = b.ConnectTcp(Endpoint{ addressA, portA }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(againB.IsOk());
	Result<TcpIp::TcpSocket> againA = a.ConnectTcp(Endpoint{ addressB, portB }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(againA.IsErr());
	VHAL_CHECK_EQ(againA.Error(), ResultStatus::busy);
	simulatedNowMs += 60000U;
	a.Poll();
	againA = a.ConnectTcp(Endpoint{ addressB, portB }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(againA.IsOk());
}


// The receiver of the stall test: a receive ring of 16384 bytes, so that it takes 10 KB while its application does not read, as the client of
// the WebSocket suite does. The sender keeps the default ring of 2048 bytes.
static constexpr auto BuildTcpReceive16k() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 2048U, 16384U);
}


using TcpReceive16kInterface = TcpIp::Interface<&BuildTcpReceive16k>;


// 10 KB from A, with the default send ring of 2048 bytes, to B, whose application reads nothing until A's ring is empty. The sender's segments
// are half its ring, 1024 bytes (TcpSegmentSizes), so two full segments fit into the ring: with Nagle on or off, the ring empties after a few
// 10 ms steps of the simulated clock, not after the delayed ACK of 200 ms (RFC 9293 section 3.8.6.3).
static void TenKilobytesFromDefaultRingDoesNotWaitForDelayedAck(bool noDelay) {
	simulatedNowMs = 1000U;
	SimulatedLink linkA(macA);
	SimulatedLink linkB(macB);
	SimulatedLink::Connect(linkA, linkB);
	TcpInterfaceOne a(linkA);
	TcpReceive16kInterface b(linkB);
	VHAL_CHECK_EQ(a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSocketSettings settingsA;
	settingsA.localPort = portA;
	settingsA.noDelay = noDelay;
	TcpIp::TcpSocketSettings settingsB;
	settingsB.localPort = portB;
	Result<TcpIp::TcpSocket> opened = a.ConnectTcp(Endpoint{ addressB, portB }, settingsA);
	VHAL_CHECK(opened.IsOk());
	TcpIp::TcpSocket socketA = opened.Value();
	opened = b.ConnectTcp(Endpoint{ addressA, portA }, settingsB);
	VHAL_CHECK(opened.IsOk());
	TcpIp::TcpSocket socketB = opened.Value();
	for (std::size_t round = 0U; round < 4U; round++) {
		a.Poll();
		b.Poll();
	}

	constexpr std::size_t streamBytes = 10240U;
	std::array<uint8, streamBytes> stream{};
	for (std::size_t index = 0U; index < streamBytes; index++) {
		stream[index] = static_cast<uint8>(index * 11U + 5U);
	}

	std::array<uint8, streamBytes> atB{};
	std::array<uint8, 512> chunk{};
	std::size_t sent = 0U;
	std::size_t received = 0U;
	const uint32 startMs = simulatedNowMs;
	uint32 emptiedMs = 0U;
	for (std::size_t round = 0U; round < 20000U && (sent < streamBytes || emptiedMs == 0U); round++) {
		simulatedNowMs += 1U;
		if (sent < streamBytes) {
			Result<uint32> accepted = a.SendTcp(socketA, std::span<const uint8>(stream.data() + sent, streamBytes - sent));
			if (accepted.IsOk()) {
				sent += accepted.Value();
			}
		}

		a.Poll();
		b.Poll();
		a.Poll();
		b.Poll();
		Result<TcpIp::TcpStatus> statusA = a.StatusOf(socketA);
		if (sent == streamBytes && emptiedMs == 0U && statusA.IsOk() && statusA.Value().writable == 2048U) {
			emptiedMs = simulatedNowMs - startMs;
		}
	}

	VHAL_CHECK_EQ(sent, streamBytes);
	VHAL_CHECK(emptiedMs > 0U && emptiedMs < 100U);
	for (std::size_t round = 0U; round < 20000U && received < streamBytes; round++) {
		simulatedNowMs += 1U;
		a.Poll();
		b.Poll();
		Result<uint32> got = b.ReceiveTcp(socketB, chunk);
		if (got.IsOk()) {
			std::copy(chunk.begin(), chunk.begin() + got.Value(), atB.begin() + static_cast<std::ptrdiff_t>(received));
			received += got.Value();
		}
	}

	VHAL_CHECK_EQ(received, streamBytes);
	VHAL_CHECK(atB == stream);
}


int main() {
	SimultaneousOpenTransferAndClose();
	TenKilobytesFromDefaultRingDoesNotWaitForDelayedAck(false);
	TenKilobytesFromDefaultRingDoesNotWaitForDelayedAck(true);
	return VhalCheck::Finish("TestInterfaceTcpPair");
}
