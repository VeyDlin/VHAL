#include "FaultLink.h"
#include "SimulatedLink.h"
#include "TcpInterfaceTestSupport.h"
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <initializer_list>
#include <span>


// Two interfaces with TCP on the two ends of one simulated wire, each end's frames through a FaultLink. The two ends open to each other with
// given local ports, so the SYNs cross (RFC 9293 section 3.5, figure 7). Then the data goes each way at once, through rings of 16 KB, and the
// connections close from each side (RFC 9293 section 3.6). Each run has one seed and one mix of faults, and the test runs eight seeds and four
// mixes. Every run starts at the same simulated time. Each end is built with a listener and with the out-of-order option or without it. The
// listener runs have a listener on the second end: the second end listens, the first one connects, and the listener accepts the connection after
// two seconds, when the handshake is done; then the same transfer and close. The listener runs take the option at no end and at both ends.
//
// The faults of a mix are set on the sending side of each end, so each frame meets the faults once. Each fault of a mix must fire above zero
// times in the runs of that mix.
using namespace InterfaceTest;


namespace TcpFaultsTest {


// The bytes of each direction of a run, the first port of each end, the start of the simulated clock, and the number of seeds.
inline constexpr std::size_t streamBytes = 307200U;
inline constexpr uint16 portA = 5001U;
inline constexpr uint16 portB = 5002U;
inline constexpr uint32 startMs = 1000U;
inline constexpr std::size_t seedCount = 8U;
inline constexpr uint32 seedXor = 0x5A5A5A5AU;


// The give-up time of the connections, in milliseconds. The default is 100 s (RFC 1122 section 4.2.3.5, at least 100 s). The test sets 600 s, so
// that a connection never ends by its give-up time in the runs of the test. With 100 s the 96 runs take the same simulated time, so no run
// waited 100 s without progress.
inline constexpr uint32 giveUpMs = 600000U;


// The bound on the simulated time from the start of the transfer to the last byte of each direction, in milliseconds. Each wait of the
// transfer is a wait for a timer: a segment that is lost is repeated when its retransmission time-out expires, and the time-out is at most
// 60 s (TcpRetransmitTimer::maximumMs, RFC 6298 section 5.5). A repeat can be lost too, and then the next wait is doubled, up to that cap. The
// mixes lose about 5 % of the frames, so a run of 300 KB, about 210 segments each way, needs repeats, and some of them wait for a time-out. The
// bound is 900 s: the longest run of the eight seeds took 183 s, and a run in which no timer runs never finishes, which is what the bound catches.
// The bound is measured, not derived from a count of repeats, since no count of repeats is known in advance.
inline constexpr uint32 transferBoundMs = 900000U;


// The time that the close and its FIN exchange may take. A lost FIN is repeated after a time-out, as the data is.
inline constexpr uint32 closeBoundMs = 60000U;


// The time that the opening may take. A lost SYN is repeated after one second, and each later one after twice the wait before it (RFC 6298
// section 2.4 and section 5.5).
inline constexpr uint32 handshakeBoundMs = 10000U;


// The time that the listener of the listener run waits before it accepts the connection, and the bound on the opening of that run, which includes
// the wait. A lost SYN is repeated as in the other runs, so the handshake is done well before the accept.
inline constexpr uint32 acceptDelayMs = 2000U;
inline constexpr uint32 listenerBoundMs = 30000U;


// The builder of the two ends: the simulated clock, the random source of the tests, one connection with rings of 16 KB, one listener, the
// statistics, and the give-up time of the run.
// Ranges is the count of TcpOutOfOrder, 0 when the option is not chosen: each end of a run is built with one of the two.
template <std::size_t Ranges>
inline constexpr auto BuildFaultInterface() {
	if constexpr (Ranges == 0U) {
		return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 16384U, 16384U).TcpListeners(1U).TcpGiveUpMs(giveUpMs).Statistics();
	} else {
		return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U, 16384U, 16384U).TcpListeners(1U).TcpOutOfOrder(Ranges).TcpGiveUpMs(giveUpMs).Statistics();
	}
}


template <std::size_t Ranges>
using FaultInterface = TcpIp::Interface<&BuildFaultInterface<Ranges>>;


// A mix of faults: its name, and its rates on the sending side of each end.
struct FaultMix {
	const char* name;
	FaultRates rates;
};


inline constexpr std::array<FaultMix, 4U> mixes = {
	FaultMix{ "loss", FaultRates{ 50U, 0U, 0U, 0U } },
	FaultMix{ "reorder", FaultRates{ 0U, 0U, 50U, 0U } },
	FaultMix{ "duplicate", FaultRates{ 0U, 50U, 0U, 0U } },
	FaultMix{ "all three with bit errors", FaultRates{ 50U, 50U, 50U, 10U } },
};


// The number of each fault that fired on both links, in both directions of the wire.
struct FaultTotals {
	uint32 lost = 0U;
	uint32 duplicated = 0U;
	uint32 reordered = 0U;
	uint32 flipped = 0U;
};


// The two ends of one wire: each end's link, its FaultLink and its interface. The wire is built anew for every run. The ends may differ in
// their option of out-of-order text, which is a type of its interface.
template <std::size_t RangesA, std::size_t RangesB>
struct FaultWire {
	SimulatedLink linkA;
	SimulatedLink linkB;
	FaultLink faultA;
	FaultLink faultB;
	FaultInterface<RangesA> a;
	FaultInterface<RangesB> b;


	FaultWire(uint32 seed, const FaultRates& rates) : linkA(macA), linkB(macB), faultA(linkA, seed), faultB(linkB, seed ^ seedXor), a(faultA), b(faultB) {
		SimulatedLink::Connect(linkA, linkB);
		faultA.SetSendRates(rates);
		faultB.SetSendRates(rates);
	}


	// One millisecond of the simulated time: each FaultLink sends the frame it holds when no next frame came, and then both interfaces poll.
	void Step() {
		simulatedNowMs += 1U;
		faultA.Poll();
		faultB.Poll();
		a.Poll();
		b.Poll();
	}


	// The counts of the faults of both links, in both directions.
	FaultTotals Totals() const {
		FaultTotals totals;
		for (const FaultCounts& counts : { faultA.GetSendCounts(), faultA.GetReceiveCounts(), faultB.GetSendCounts(), faultB.GetReceiveCounts() }) {
			totals.lost += counts.lost;
			totals.duplicated += counts.duplicated;
			totals.reordered += counts.reordered;
			totals.flipped += counts.flipped;
		}

		return totals;
	}
};


// The payloads of a run: what each end sends, and what each end takes.
struct Payloads {
	std::array<uint8, streamBytes> fromA{};
	std::array<uint8, streamBytes> fromB{};
	std::array<uint8, streamBytes> atA{};
	std::array<uint8, streamBytes> atB{};
};


// A pattern whose bytes depend on their position and on the seed, so that a byte out of place is seen.
inline void FillPosition(std::span<uint8> bytes, uint32 seed) {
	for (std::size_t offset = 0U; offset < bytes.size(); offset++) {
		uint32 mixed = static_cast<uint32>(offset) * 2654435761U + seed;
		bytes[offset] = static_cast<uint8>(mixed >> 24U);
	}
}


// How far one end has come: the bytes it has sent and the bytes it has taken.
struct Progress {
	std::size_t sent = 0U;
	std::size_t taken = 0U;
};


// One step of one end: it sends what the ring accepts and takes what waits. A refusal is not counted here, since the run's checks see the data.
template <typename EndInterface>
inline void StepEnd(EndInterface& end, TcpIp::TcpSocket socket, std::span<const uint8> outgoing, std::span<uint8> incoming, Progress& progress) {
	if (progress.sent < outgoing.size()) {
		Result<uint32> accepted = end.SendTcp(socket, outgoing.subspan(progress.sent));
		if (accepted.IsOk()) {
			progress.sent += accepted.Value();
		}
	}

	if (progress.taken < incoming.size()) {
		Result<uint32> received = end.ReceiveTcp(socket, incoming.subspan(progress.taken));
		if (received.IsOk()) {
			progress.taken += received.Value();
		}
	}
}


// The data each way once the connections are established, the close from A, and the slots after it. Every check of the transfer is made here. Returns
// the simulated time of the transfer, from its start to the last byte of each direction.
template <std::size_t RangesA, std::size_t RangesB>
inline uint32 TransferAndClose(FaultWire<RangesA, RangesB>& wire, TcpIp::TcpSocket socketA, TcpIp::TcpSocket socketB, Payloads& payloads) {
	uint32 transferStart = simulatedNowMs;
	Progress progressA;
	Progress progressB;
	std::span<const uint8> outgoingA(payloads.fromA);
	std::span<const uint8> outgoingB(payloads.fromB);
	std::span<uint8> incomingA(payloads.atA);
	std::span<uint8> incomingB(payloads.atB);
	while ((progressA.taken < streamBytes || progressB.taken < streamBytes) && simulatedNowMs - transferStart < transferBoundMs) {
		StepEnd(wire.a, socketA, outgoingA, incomingA, progressA);
		StepEnd(wire.b, socketB, outgoingB, incomingB, progressB);
		wire.Step();
	}

	uint32 elapsed = simulatedNowMs - transferStart;
	VHAL_CHECK_EQ(progressA.taken, streamBytes);
	VHAL_CHECK_EQ(progressB.taken, streamBytes);
	VHAL_CHECK(elapsed < transferBoundMs);
	VHAL_CHECK(std::equal(payloads.atA.begin(), payloads.atA.end(), payloads.fromB.begin()));
	VHAL_CHECK(std::equal(payloads.atB.begin(), payloads.atB.end(), payloads.fromA.begin()));

	// A closes first. B reads the end of the stream, then closes. A keeps its slot in TIME-WAIT until 2 MSL after the FIN of B.
	VHAL_CHECK_EQ(wire.a.CloseTcp(socketA), ResultStatus::ok);
	uint32 closeStart = simulatedNowMs;
	bool endSeen = false;
	std::array<uint8, 64> scratch{};
	while (!endSeen && simulatedNowMs - closeStart < closeBoundMs) {
		wire.Step();
		Result<uint32> end = wire.b.ReceiveTcp(socketB, scratch);
		endSeen = end.IsErr() && end.Error() == ResultStatus::connectionClosed;
	}

	VHAL_CHECK(endSeen);
	VHAL_CHECK_EQ(wire.b.CloseTcp(socketB), ResultStatus::ok);
	for (std::size_t round = 0U; round < 10000U; round++) {
		wire.Step();
	}

	// The slots are free after 2 MSL (60 s): the one of A, which closed first, and the one of B.
	simulatedNowMs += 60000U;
	wire.Step();
	Result<TcpIp::TcpSocket> againA = wire.a.ConnectTcp(Endpoint{ addressB, portB }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(againA.IsOk());
	Result<TcpIp::TcpSocket> againB = wire.b.ConnectTcp(Endpoint{ addressA, portA }, TcpIp::TcpSocketSettings{});
	VHAL_CHECK(againB.IsOk());
	return elapsed;
}


// One run: the opening, the data each way, the close from A, and the slots after it. Every check of the run is made here, and the faults that
// fired are added to totals. Returns the simulated time of the transfer, from its start to the last byte of each direction.
template <std::size_t RangesA, std::size_t RangesB>
inline uint32 RunOne(const FaultMix& mix, uint32 seed, FaultTotals& totals) {
	static Payloads payloads;
	FillPosition(payloads.fromA, static_cast<uint32>(seed * 3U + 1U));
	FillPosition(payloads.fromB, static_cast<uint32>(seed * 5U + 2U));
	simulatedNowMs = startMs;
	FaultWire<RangesA, RangesB> wire(seed, mix.rates);
	VHAL_CHECK_EQ(wire.a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(wire.b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	TcpIp::TcpSocketSettings settingsA;
	settingsA.localPort = portA;
	TcpIp::TcpSocketSettings settingsB;
	settingsB.localPort = portB;
	Result<TcpIp::TcpSocket> openedA = wire.a.ConnectTcp(Endpoint{ addressB, portB }, settingsA);
	Result<TcpIp::TcpSocket> openedB = wire.b.ConnectTcp(Endpoint{ addressA, portA }, settingsB);
	VHAL_CHECK(openedA.IsOk());
	VHAL_CHECK(openedB.IsOk());
	if (openedA.IsErr() || openedB.IsErr()) {
		return 0U;
	}

	TcpIp::TcpSocket socketA = openedA.Value();
	TcpIp::TcpSocket socketB = openedB.Value();
	uint32 handshakeStart = simulatedNowMs;
	bool established = false;
	while (!established && simulatedNowMs - handshakeStart < handshakeBoundMs) {
		wire.Step();
		Result<TcpIp::TcpStatus> statusA = wire.a.StatusOf(socketA);
		Result<TcpIp::TcpStatus> statusB = wire.b.StatusOf(socketB);
		established = statusA.IsOk() && statusB.IsOk() && statusA.Value().state == TcpIp::TcpState::established && statusB.Value().state == TcpIp::TcpState::established;
	}

	VHAL_CHECK(established);
	if (!established) {
		return 0U;
	}

	uint32 elapsed = TransferAndClose(wire, socketA, socketB, payloads);

	FaultTotals counts = wire.Totals();
	totals.lost += counts.lost;
	totals.duplicated += counts.duplicated;
	totals.reordered += counts.reordered;
	totals.flipped += counts.flipped;
	return elapsed;
}


// One run with a listener on the second end: B listens on portB, A connects to it, and B accepts the connection only after acceptDelayMs, so the
// handshake completes before the application takes it. Then the same transfer and close as RunOne, and B's listener is closed at the end.
// Returns the simulated time of the transfer.
template <std::size_t RangesA, std::size_t RangesB>
inline uint32 RunListenerOne(const FaultMix& mix, uint32 seed, FaultTotals& totals) {
	static Payloads payloads;
	FillPosition(payloads.fromA, static_cast<uint32>(seed * 3U + 1U));
	FillPosition(payloads.fromB, static_cast<uint32>(seed * 5U + 2U));
	simulatedNowMs = startMs;
	FaultWire<RangesA, RangesB> wire(seed, mix.rates);
	VHAL_CHECK_EQ(wire.a.SetAddress(addressA, netmask24, noAddress), ResultStatus::ok);
	VHAL_CHECK_EQ(wire.b.SetAddress(addressB, netmask24, noAddress), ResultStatus::ok);

	Result<TcpIp::TcpListener> listener = wire.b.ListenTcp(portB);
	VHAL_CHECK(listener.IsOk());
	if (listener.IsErr()) {
		return 0U;
	}

	Result<TcpIp::TcpSocket> openedA = wire.a.ConnectTcp(Endpoint{ addressB, portB });
	VHAL_CHECK(openedA.IsOk());
	if (openedA.IsErr()) {
		return 0U;
	}

	TcpIp::TcpSocket socketA = openedA.Value();
	TcpIp::TcpSocket socketB;
	bool accepted = false;
	uint32 listenStart = simulatedNowMs;
	while (!accepted && simulatedNowMs - listenStart < listenerBoundMs) {
		wire.Step();
		if (simulatedNowMs - listenStart >= acceptDelayMs) {
			Result<TcpIp::TcpSocket> handle = wire.b.AcceptTcp(listener.Value());
			if (handle.IsOk()) {
				socketB = handle.Value();
				accepted = true;
			}
		}
	}

	VHAL_CHECK(accepted);
	if (!accepted) {
		return 0U;
	}

	uint32 elapsed = TransferAndClose(wire, socketA, socketB, payloads);
	VHAL_CHECK_EQ(wire.b.CloseTcpListener(listener.Value()), ResultStatus::ok);
	FaultTotals counts = wire.Totals();
	totals.lost += counts.lost;
	totals.duplicated += counts.duplicated;
	totals.reordered += counts.reordered;
	totals.flipped += counts.flipped;
	return elapsed;
}


// The faults of the mix must each fire above zero in its runs: the loss, the duplicates, the reorders, and the bit errors when the mix has them.
inline void CheckMixFired(const FaultMix& mix, const FaultTotals& totals) {
	if (mix.rates.loss > 0U) {
		VHAL_CHECK(totals.lost > 0U);
	}

	if (mix.rates.duplicate > 0U) {
		VHAL_CHECK(totals.duplicated > 0U);
	}

	if (mix.rates.reorder > 0U) {
		VHAL_CHECK(totals.reordered > 0U);
	}

	if (mix.rates.bitFlip > 0U) {
		VHAL_CHECK(totals.flipped > 0U);
	}
}


// Every seed under every mix, in three placements of TcpOutOfOrder(4): without it, with it at one end, and with it at both ends. Each run is the
// same seed, so the faults are the same frames in each placement. The data arrives identical, both sides close, the slots are free after 2 MSL,
// each fault of the mix fires in each placement, and the simulated time of each transfer is below its bound. The time of each run is printed,
// with the longest of each placement, for information. The listener run of the first mix has the same two placements of the option at its ends
// (none, and both), and its faults and its time are checked and printed the same way.
// The placements of the option: no end has it, the first end has it, and both have it.
inline constexpr std::size_t placementCount = 3U;

inline void TransferUnderFaults() {
	std::array<uint32, placementCount> longest{};
	for (const FaultMix& mix : mixes) {
		std::array<FaultTotals, placementCount> totals{};
		for (std::size_t index = 0U; index < seedCount; index++) {
			uint32 seed = 0x1000U * static_cast<uint32>(index + 1U) + 7U;
			std::array<uint32, placementCount> elapsed{};
			elapsed[0] = RunOne<0U, 0U>(mix, seed, totals[0]);
			elapsed[1] = RunOne<4U, 0U>(mix, seed, totals[1]);
			elapsed[2] = RunOne<4U, 4U>(mix, seed, totals[2]);
			std::printf("TestInterfaceTcpFaults: %s, seed %u: no option %u ms, one end %u ms, both ends %u ms\n", mix.name, static_cast<unsigned>(seed),
				static_cast<unsigned>(elapsed[0]), static_cast<unsigned>(elapsed[1]), static_cast<unsigned>(elapsed[2]));
			for (std::size_t placement = 0U; placement < placementCount; placement++) {
				longest[placement] = elapsed[placement] > longest[placement] ? elapsed[placement] : longest[placement];
			}
		}

		for (std::size_t placement = 0U; placement < placementCount; placement++) {
			CheckMixFired(mix, totals[placement]);
		}
	}

	// The listener run: the first mix, with the seed of its first run, has the listener on the second end. Its two placements are the option at
	// no end and at both ends.
	FaultTotals listenerTotalsNone;
	uint32 listenedNone = RunListenerOne<0U, 0U>(mixes[0U], 0x1000U + 7U, listenerTotalsNone);
	FaultTotals listenerTotalsBoth;
	uint32 listenedBoth = RunListenerOne<4U, 4U>(mixes[0U], 0x1000U + 7U, listenerTotalsBoth);
	CheckMixFired(mixes[0U], listenerTotalsNone);
	CheckMixFired(mixes[0U], listenerTotalsBoth);

	std::printf("TestInterfaceTcpFaults: the longest transfer took %u ms without the option, %u ms with it at one end and %u ms with it at both ends "
				"(bound %u ms, information)\n",
		static_cast<unsigned>(longest[0]), static_cast<unsigned>(longest[1]), static_cast<unsigned>(longest[2]), static_cast<unsigned>(transferBoundMs));
	std::printf("TestInterfaceTcpFaults: the listener run took %u ms without the option and %u ms with it at both ends (bound %u ms, information)\n",
		static_cast<unsigned>(listenedNone), static_cast<unsigned>(listenedBoth), static_cast<unsigned>(transferBoundMs));
}


} // namespace TcpFaultsTest


int main() {
	TcpFaultsTest::TransferUnderFaults();
	return VhalCheck::Finish("TestInterfaceTcpFaults");
}
