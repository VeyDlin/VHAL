#include "FaultLink.h"
#include "TcpInterfaceTestSupport.h"
#include "TcpMemoryTestAccess.h"
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <span>


// A deterministic random run of two interfaces with Tcp(4) and 536-byte rings, with and without TcpOutOfOrder(4) at both ends, on two simulated
// wires with faults (FaultLink: loss, duplicates, reordering and bit flips) and refusals (a wire that is down refuses every frame; a wire whose
// other end does not poll refuses the frames once its queue is full). The steps open pairs of connections by simultaneous open, and lone ones,
// send and receive, close, abort, shut down, call stale handles, inject random segments and ICMP errors, segments for the entries of the
// TIME-WAIT table and SYNs to the listeners from ports that nobody answers, change the address, and move the clock by 0, 1, 200, 1000
// and 60000 ms, across the wrap of 2^32. After each step: the bytes received are a prefix of the bytes sent; a stale handle is notExist and a
// live one is valid; the slot of a handle let go is free within probeBoundMs (the bound is checked at the probes and in full at the end of the run);
// the counters are monotone, connectionsOpened is the number of connections the run opened, and segmentsSent equals the TCP frames that the link
// took, plus the frames that the pending table dropped, plus at most one frame that still waits there. Each seed gives the same run.
// Each host also has a listener, which it opens and closes at times. The other host connects to it, and the listener accepts those connections
// late or never: an accepted connection is a pair's end, and its bytes are checked against the other end, while a connection that nobody accepts
// receives nothing. Closing a listener resets the connections that nobody accepted. The end of the run closes the listeners, and then every
// slot must be free.
using namespace InterfaceTest;


// The interface of the run: Tcp(4) with rings of 536 bytes, two listeners, the statistics, and the timers at the least of their ranges, so that a
// connection that cannot finish ends within seconds of simulated time. Ranges is the count of TcpOutOfOrder, 0 when the option is not chosen.
template <std::size_t Ranges, bool FromAllocator>
inline constexpr auto BuildRandomHost() {
	if constexpr (Ranges == 0U && !FromAllocator) {
		return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Statistics().Tcp(4U, 536U, 536U).TcpListeners(2U).TcpMinimumRetransmitMs(200U).TcpMaximumSegmentLifetimeMs(1000U).TcpGiveUpMs(1000U);
	} else if constexpr (Ranges == 0U) {
		return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Statistics().Tcp(4U, 536U, 536U).TcpBuffersFromAllocator().TcpListeners(2U).TcpMinimumRetransmitMs(200U).TcpMaximumSegmentLifetimeMs(1000U).TcpGiveUpMs(1000U);
	} else if constexpr (!FromAllocator) {
		return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Statistics().Tcp(4U, 536U, 536U).TcpListeners(2U).TcpOutOfOrder(Ranges).TcpMinimumRetransmitMs(200U).TcpMaximumSegmentLifetimeMs(1000U).TcpGiveUpMs(1000U);
	} else {
		return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Statistics().Tcp(4U, 536U, 536U).TcpBuffersFromAllocator().TcpListeners(2U).TcpOutOfOrder(Ranges).TcpMinimumRetransmitMs(200U).TcpMaximumSegmentLifetimeMs(1000U).TcpGiveUpMs(1000U);
	}
}


template <std::size_t Ranges, bool FromAllocator>
using RandomHost = TcpIp::Interface<&BuildRandomHost<Ranges, FromAllocator>>;


// The bound after which the slot of a released handle must be free. A released connection gives up one give-up time (1 s) after its last
// progress, and each acknowledgment of new data starts that time again (RFC 9293 section 3.8.6.1). The send ring of 536 bytes can take at most
// 536 such acknowledgments of one byte each, plus the SYN and the FIN, so the bound is 538 give-up times and 2 MSL (2 s), with a margin.
inline constexpr uint32 probeBoundMs = 600000U;
// The second of the end of the run from which the wire is silent: the bound and one second more, since a round is one second.
inline constexpr uint32 quietRound = probeBoundMs / 1000U + 1U;
// The rounds in which the exchange of the two hosts must end when the clock stands still. The four connections of a host hold at most 536 bytes
// each way, so an exchange that ends takes a few rounds, also when every segment carries one byte only to be dropped and sent again.
inline constexpr uint32 silenceRounds = 5000U;
inline constexpr std::size_t hostSlotCount = 4U;
inline constexpr std::size_t connectionCapacity = 256U;
inline constexpr std::size_t noConnection = connectionCapacity;
inline constexpr std::size_t maximumSendBytes = 700U;
inline constexpr std::size_t maximumReceiveBytes = 600U;
inline constexpr std::size_t maximumDataBytes = 1400U;
inline constexpr std::size_t maximumOptionBytes = 40U;
inline constexpr uint16 discardPort = 9U;
inline constexpr uint16 closedPortBase = 7000U;
inline constexpr uint32 startMs = 0xFFFF0000U;
// The port of the listener of each host, and the first local port of the connections that connect to a listener. The backlog of each listener.
inline constexpr uint16 listenerPortBase = 6100U;
inline constexpr uint16 listenerPairPortBase = 8000U;
inline constexpr uint32 listenerBacklog = 1U;


// The bytes of a stream at a position. A receiver that takes a byte from another place, or from another stream, sees a mismatch.
static uint8 StreamByte(uint32 stream, uint64 position) {
	uint32 mixed = (stream * 2654435761U) ^ (static_cast<uint32>(position) * 40503U);
	return static_cast<uint8>((mixed >> 11U) ^ mixed);
}


// True when the statistics now are not below the ones before, in any counter.
static bool NotBelow(const TcpIp::TcpStatistics& now, const TcpIp::TcpStatistics& before) {
	return now.connectionsOpened >= before.connectionsOpened && now.connectionsFailed >= before.connectionsFailed && now.segmentsSent >= before.segmentsSent &&
		now.segmentsReceived >= before.segmentsReceived && now.segmentsRetransmitted >= before.segmentsRetransmitted &&
		now.segmentsDroppedBadChecksum >= before.segmentsDroppedBadChecksum && now.resetsSent >= before.resetsSent && now.resetsReceived >= before.resetsReceived;
}


// A xorshift generator of the run. The seed is its only input, so a run repeats.
class RandomSource {
public:
	explicit RandomSource(uint32 seed) : state(seed == 0U ? 1U : seed) {
	}


	uint32 Next() {
		state ^= state << 13U;
		state ^= state >> 17U;
		state ^= state << 5U;
		return state;
	}


	// A number below bound, which is not 0.
	uint32 Below(uint32 bound) {
		return Next() % bound;
	}


	// True with the chance of perThousand in 1000.
	bool ChancePerThousand(uint32 perThousand) {
		return Below(1000U) < perThousand;
	}


private:
	uint32 state;
};


// The link under a host. It passes everything to the fault link, and counts the TCP frames that the fault link took. It keeps the sequence and
// acknowledgment numbers of the last one, so that the random segments of the other host can lie near them.
class CountingLink : public EthernetLink {
public:
	std::size_t acceptedTcp = 0U;
	uint32 lastSequence = 0U;
	uint32 lastAcknowledgment = 0U;


private:
	FaultLink& inner;


public:
	explicit CountingLink(FaultLink& given) : inner(given) {
	}


	MacAddress GetMacAddress() const override {
		return inner.GetMacAddress();
	}


	uint16 GetMtu() const override {
		return inner.GetMtu();
	}


	bool IsLinkUp() const override {
		return inner.IsLinkUp();
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		return inner.SetLinkStateHandler(handler);
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		ResultStatus status = inner.SendFrame(frame);
		if (status == ResultStatus::ok && frame.size() >= 46U && EtherTypeOf(frame) == 0x0800U && frame[23] == 6U) {
			acceptedTcp++;
			lastSequence = ReadBe32(frame, 38U);
			lastAcknowledgment = ReadBe32(frame, 42U);
		}

		return status;
	}


	std::span<const uint8> PeekFrame() override {
		return inner.PeekFrame();
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		return inner.ReleaseFrame(frame);
	}
};


// One TCP segment as the random steps build it: the header fields, the options as raw bytes (their length is a multiple of four, and their
// content is random, so every option length and kind comes up), the data, and a corrupt checksum on request.
struct RawSegment {
	uint16 sourcePort = 0U;
	uint16 destinationPort = 0U;
	uint32 sequence = 0U;
	uint32 acknowledgment = 0U;
	uint8 flags = 0U;
	uint16 window = 0U;
	std::size_t optionsLength = 0U;
	std::array<uint8, maximumOptionBytes> options{};
	std::span<const uint8> data;
	bool corrupt = false;
};


// Encodes a raw segment with its checksum over the pseudo-header of source and destination. Returns the length of the segment.
static std::size_t EncodeRawSegment(const RawSegment& segment, Ipv4Address source, Ipv4Address destination, std::span<uint8> bytes) {
	std::size_t headerLength = TcpIp::TcpSegment::minimumHeaderSize + segment.optionsLength;
	std::size_t length = headerLength + segment.data.size();
	bytes[0] = static_cast<uint8>(segment.sourcePort >> 8U);
	bytes[1] = static_cast<uint8>(segment.sourcePort & 0xFFU);
	bytes[2] = static_cast<uint8>(segment.destinationPort >> 8U);
	bytes[3] = static_cast<uint8>(segment.destinationPort & 0xFFU);
	for (std::size_t index = 0U; index < 4U; index++) {
		bytes[4U + index] = static_cast<uint8>(segment.sequence >> (24U - 8U * index));
		bytes[8U + index] = static_cast<uint8>(segment.acknowledgment >> (24U - 8U * index));
	}

	bytes[12] = static_cast<uint8>((headerLength / 4U) << 4U);
	bytes[13] = segment.flags;
	bytes[14] = static_cast<uint8>(segment.window >> 8U);
	bytes[15] = static_cast<uint8>(segment.window & 0xFFU);
	bytes[16] = 0U;
	bytes[17] = 0U;
	bytes[18] = 0U;
	bytes[19] = 0U;
	for (std::size_t index = 0U; index < segment.optionsLength; index++) {
		bytes[TcpIp::TcpSegment::minimumHeaderSize + index] = segment.options[index];
	}

	for (std::size_t index = 0U; index < segment.data.size(); index++) {
		bytes[headerLength + index] = segment.data[index];
	}

	TcpIp::InternetChecksum sum;
	TcpIp::Ipv4Packet::AddPseudoHeader(sum, source, destination, TcpIp::Ipv4Packet::protocolTcp, static_cast<uint16>(length));
	sum.Add(std::span<const uint8>(bytes.data(), length));
	uint16 checksum = sum.Finish();
	if (segment.corrupt) {
		checksum = static_cast<uint16>(checksum ^ 0x0101U);
	}

	bytes[16] = static_cast<uint8>(checksum >> 8U);
	bytes[17] = static_cast<uint8>(checksum & 0xFFU);
	return length;
}


// The frame of an IPv4 datagram with the given payload, from sourceMac to destinationMac. A frame of length 0 is returned when the codecs
// refuse the datagram, which no step expects.
static TestFrame WrapIpv4(MacAddress sourceMac, MacAddress destinationMac, Ipv4Address source, Ipv4Address destination, std::span<const uint8> payload, uint16 identification) {
	TestFrame frame;
	TcpIp::Ipv4Packet datagram;
	datagram.identification = identification;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolTcp;
	datagram.source = source;
	datagram.destination = destination;
	datagram.payload = payload;
	std::array<uint8, EthernetLink::MaxFrameSize> ipBytes{};
	Result<std::size_t> ipSize = datagram.Encode(ipBytes);
	if (ipSize.IsErr()) {
		return frame;
	}

	TcpIp::EthernetFrame ethernet;
	ethernet.destination = destinationMac;
	ethernet.source = sourceMac;
	ethernet.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	ethernet.payload = std::span<const uint8>(ipBytes.data(), ipSize.Value());
	Result<std::size_t> frameSize = ethernet.Encode(frame.bytes);
	if (frameSize.IsOk()) {
		frame.length = frameSize.Value();
	}

	return frame;
}


// The state of one connection of the run, which one host holds. A pair has a partner with the other host, and its streams are the numbers of
// the bytes that each end sends and receives. A lone connection has no partner and receives nothing. A partner is cleared when its entry is
// given to another connection, so a bound is checked only while the partner is there.
struct Connection {
	bool used = false;
	bool held = false;
	bool lone = false;
	std::size_t host = 0U;
	std::size_t partner = noConnection;
	TcpIp::TcpSocket handle;
	Endpoint remote;
	uint16 localPort = 0U;
	uint32 outgoingStream = 0U;
	uint32 incomingStream = 0U;
	uint64 sent = 0U;
	uint64 received = 0U;
	uint32 releasedMs = 0U;
};


// One run of one seed. The links and the hosts are members, so their references stay valid for the whole run.
// The run of one seed with both hosts built with Ranges ranges of TcpOutOfOrder (0 for none): the two hosts have one type, since Host returns one.
template <std::size_t Ranges, bool FromAllocator>
class BasicRandomRun {
public:
	explicit BasicRandomRun(uint32 seed);
	void Execute(std::size_t steps);


private:
	RandomSource random;
	SimulatedLink wireA;
	SimulatedLink wireB;
	FaultLink faultA;
	FaultLink faultB;
	CountingLink countingA;
	CountingLink countingB;
	CountingPinnedAllocator memoryA;
	CountingPinnedAllocator memoryB;
	RandomHost<Ranges, FromAllocator> hostA;
	RandomHost<Ranges, FromAllocator> hostB;
	std::array<Connection, connectionCapacity> connections{};
	std::array<uint32, 2U> opened{};
	std::array<bool, 2U> hasAddress{};
	std::array<uint32, 2U> restoreIn{};
	std::array<uint32, 2U> linkDownIn{};
	std::array<TcpIp::TcpStatistics, 2U> previous{};
	uint32 nextStream = 1U;
	uint32 pairCount = 0U;
	uint32 listenerPairCount = 0U;
	std::array<TcpIp::TcpListener, 2U> listeners{};
	std::array<bool, 2U> listening{};


	void Step(std::size_t step);
	void ListenerStep();
	void OpenListenerPair();
	void AcceptOn(std::size_t index);
	void AdvanceClock();
	void ChangeLinksAndAddresses();
	void RestoreAddress(std::size_t index);
	void PollHosts();
	void OpenPair();
	void OpenLone();
	void SendOnHeld();
	void ReceiveOnHeld();
	void LetGoHeld();
	void ShutdownHeld();
	void CallStale();
	void CheckStatus();
	void InjectSegment();
	void InjectTimeWaitSegment();
	void InjectListenerSyn();
	void InjectIcmp();
	void ProbeSlots(std::size_t index);
	void CheckBlocks();
	bool IsConnectRefusal(ResultStatus status) const;
	void SetFaults(bool on);
	void CheckSilence();
	void CheckCounters();
	void Drain();
	std::size_t FreeEntry(std::size_t excluded);
	std::size_t RandomEntry(bool wantHeld);
	void ForgetPartnerOf(std::size_t index);
	void Record(std::size_t index, bool lone, std::size_t host, std::size_t partner, const TcpIp::TcpSocket& handle, Endpoint remote, uint16 localPort, uint32 outgoingStream, uint32 incomingStream);
	uint32 EdgeOffset();
	std::size_t HeldCount(std::size_t index) const;
	std::size_t YoungReleasedCount(std::size_t index) const;
	Ipv4Address AddressOf(std::size_t index) const;
	MacAddress MacOf(std::size_t index) const;
	uint16 ListenPortOf(std::size_t index) const;
	uint32 PendingBound(std::size_t index) const;
	std::size_t FindAwaitingEnd(std::size_t index, Endpoint peer) const;
	RandomHost<Ranges, FromAllocator>& Host(std::size_t index);
	SimulatedLink& Wire(std::size_t index);
	CountingLink& Counting(std::size_t index);
};


template <std::size_t Ranges, bool FromAllocator>
BasicRandomRun<Ranges, FromAllocator>::BasicRandomRun(uint32 seed) :
	random(seed),
	wireA(macA),
	wireB(macB),
	faultA(wireA, seed ^ 0x51U),
	faultB(wireB, seed ^ 0xA7U),
	countingA(faultA),
	countingB(faultB),
	hostA(countingA),
	hostB(countingB) {
	simulatedNowMs = startMs;
	SimulatedLink::Connect(wireA, wireB);
	if constexpr (FromAllocator) {
		VHAL_CHECK_EQ(hostA.SetTcpAllocator(memoryA), ResultStatus::ok);
		VHAL_CHECK_EQ(hostB.SetTcpAllocator(memoryB), ResultStatus::ok);
	}

	SetFaults(true);
	VHAL_CHECK_EQ(hostA.SetAddress(addressA, netmask24, addressB), ResultStatus::ok);
	VHAL_CHECK_EQ(hostB.SetAddress(addressB, netmask24, addressA), ResultStatus::ok);
	hasAddress[0] = true;
	hasAddress[1] = true;
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::Execute(std::size_t steps) {
	for (std::size_t step = 0U; step < steps; step++) {
		Step(step);
		if constexpr (FromAllocator) {
			CheckBlocks();
		}
	}

	Drain();
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::Step(std::size_t step) {
	AdvanceClock();
	ChangeLinksAndAddresses();
	if constexpr (FromAllocator) {
		// Each allocator refuses for a while and then gives again, so that a connect or a SYN meets no memory now and then.
		if (random.ChancePerThousand(40U)) {
			memoryA.refusing = !memoryA.refusing;
		}

		if (random.ChancePerThousand(40U)) {
			memoryB.refusing = !memoryB.refusing;
		}
	}

	if (random.ChancePerThousand(200U)) {
		InjectTimeWaitSegment();
	}

	if (random.ChancePerThousand(150U)) {
		InjectListenerSyn();
	}

	uint32 action = random.Below(100U);
	if (action < 15U) {
		OpenPair();
	} else if (action < 16U) {
		OpenLone();
	} else if (action < 55U) {
		SendOnHeld();
	} else if (action < 60U) {
		LetGoHeld();
	} else if (action < 63U) {
		ShutdownHeld();
	} else if (action < 68U) {
		CallStale();
	} else if (action < 72U) {
		CheckStatus();
	} else if (action < 76U) {
		InjectSegment();
	} else if (action < 78U) {
		InjectIcmp();
	} else if (action < 81U) {
		ListenerStep();
	} else if (action < 86U) {
		OpenListenerPair();
	} else if (action < 96U) {
		AcceptOn(random.Below(2U));
	}

	PollHosts();
	ReceiveOnHeld();
	ReceiveOnHeld();
	if (step % 400U == 0U) {
		ProbeSlots(0U);
		ProbeSlots(1U);
	}

	if (step % 50U == 0U) {
		CheckSilence();
	}

	if (step % 500U == 0U) {
		CheckCounters();
	}
}


// The clock moves by 0, 1, 200, 1000 or 60000 ms: most steps are short, and the long jumps end the connections that wait, the ARP entries and
// the TIME-WAIT periods at once. The start is near the wrap of 2^32, so the run crosses it.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::AdvanceClock() {
	uint32 pick = random.Below(1000U);
	uint32 delta = 60000U;
	if (pick < 450U) {
		delta = 0U;
	} else if (pick < 900U) {
		delta = 1U;
	} else if (pick < 980U) {
		delta = 200U;
	} else if (pick < 995U) {
		delta = 1000U;
	}

	simulatedNowMs += delta;
}


// The refusals and the address changes: a wire goes down for a few steps (it refuses every frame and loses its queue), an address is cleared
// and comes back, the same address is set with another gateway (a next hop that changes), and a different address is set and undone.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::ChangeLinksAndAddresses() {
	for (std::size_t index = 0U; index < 2U; index++) {
		if (linkDownIn[index] > 0U) {
			linkDownIn[index]--;
			if (linkDownIn[index] == 0U) {
				Wire(index).SetUp(true);
			}
		}

		if (restoreIn[index] > 0U) {
			restoreIn[index]--;
			if (restoreIn[index] == 0U) {
				RestoreAddress(index);
			}
		}
	}

	if (random.ChancePerThousand(3U)) {
		std::size_t index = random.Below(2U);
		Wire(index).SetUp(false);
		linkDownIn[index] = 1U + random.Below(4U);
	}

	if (random.ChancePerThousand(2U)) {
		std::size_t index = random.Below(2U);
		Host(index).ClearAddress();
		hasAddress[index] = false;
		restoreIn[index] = 1U + random.Below(3U);
	}

	if (random.ChancePerThousand(2U)) {
		std::size_t index = random.Below(2U);
		Ipv4Address gateway = random.ChancePerThousand(500U) ? AddressOf(1U - index) : noAddress;
		VHAL_CHECK(Host(index).SetAddress(AddressOf(index), netmask24, gateway) != ResultStatus::invalidParameter);
		hasAddress[index] = true;
	}

	if (random.ChancePerThousand(1U)) {
		std::size_t index = random.Below(2U);
		Ipv4Address other(192U, 168U, 1U, static_cast<uint8>(30U + index));
		VHAL_CHECK(Host(index).SetAddress(other, netmask24, AddressOf(1U - index)) != ResultStatus::invalidParameter);
		hasAddress[index] = true;
		restoreIn[index] = 1U + random.Below(3U);
	}
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::RestoreAddress(std::size_t index) {
	Host(index).SetAddress(AddressOf(index), netmask24, AddressOf(1U - index));
	hasAddress[index] = true;
}


// Each host polls, in a random order, and a host skips its poll now and then, so that a frame waits at the other end for a while.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::PollHosts() {
	bool reverse = random.ChancePerThousand(500U);
	for (std::size_t position = 0U; position < 2U; position++) {
		std::size_t index = reverse ? 1U - position : position;
		if (random.ChancePerThousand(950U)) {
			Host(index).Poll();
		}
	}
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::OpenPair() {
	if (!hasAddress[0] || !hasAddress[1]) {
		return;
	}

	if (HeldCount(0U) >= 2U || HeldCount(1U) >= 2U) {
		return;
	}

	std::size_t first = FreeEntry(noConnection);
	if (first == noConnection) {
		return;
	}

	std::size_t second = FreeEntry(first);
	if (second == noConnection) {
		return;
	}

	uint16 portA = static_cast<uint16>(5000U + pairCount % 16U);
	uint16 portB = static_cast<uint16>(6000U + pairCount % 16U);
	pairCount++;
	TcpIp::TcpSocketSettings settingsA;
	settingsA.localPort = portA;
	settingsA.noDelay = random.ChancePerThousand(200U);
	settingsA.connectTimeoutMs = random.ChancePerThousand(500U) ? 3000U : 8000U;
	settingsA.keepAliveMs = random.ChancePerThousand(300U) ? 2000U : 0U;
	TcpIp::TcpSocketSettings settingsB = settingsA;
	settingsB.localPort = portB;
	Result<TcpIp::TcpSocket> handleA = Host(0U).ConnectTcp(Endpoint{ addressB, portB }, settingsA);
	if (handleA.IsErr()) {
		VHAL_CHECK(IsConnectRefusal(handleA.Error()));
		return;
	}

	opened[0U]++;
	Result<TcpIp::TcpSocket> handleB = Host(1U).ConnectTcp(Endpoint{ addressA, portA }, settingsB);
	uint32 streamA = nextStream;
	uint32 streamB = nextStream + 1U;
	nextStream += 2U;
	if (handleB.IsErr()) {
		VHAL_CHECK(IsConnectRefusal(handleB.Error()));
		VHAL_CHECK_EQ(Host(0U).AbortTcp(handleA.Value()), ResultStatus::ok);
		ForgetPartnerOf(first);
		Record(first, false, 0U, noConnection, handleA.Value(), Endpoint{ addressB, portB }, portA, streamA, streamB);
		connections[first].held = false;
		connections[first].releasedMs = simulatedNowMs;
		return;
	}

	opened[1U]++;
	ForgetPartnerOf(first);
	ForgetPartnerOf(second);
	Record(first, false, 0U, second, handleA.Value(), Endpoint{ addressB, portB }, portA, streamA, streamB);
	Record(second, false, 1U, first, handleB.Value(), Endpoint{ addressA, portA }, portB, streamB, streamA);
}


// A connection without a partner: to a port of the other host that nothing listens on (it is refused), or off the subnet, where the gateway
// takes the segments and nothing answers.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::OpenLone() {
	std::size_t index = random.Below(2U);
	if (!hasAddress[index]) {
		return;
	}

	std::size_t entry = FreeEntry(noConnection);
	if (entry == noConnection) {
		return;
	}

	Endpoint remote{ Ipv4Address(10U, 0U, 0U, 9U), 80U };
	if (random.ChancePerThousand(500U)) {
		remote = Endpoint{ AddressOf(1U - index), static_cast<uint16>(closedPortBase + random.Below(8U)) };
	}

	TcpIp::TcpSocketSettings settings;
	settings.connectTimeoutMs = random.ChancePerThousand(500U) ? 4000U : 8000U;
	Result<TcpIp::TcpSocket> handle = Host(index).ConnectTcp(remote, settings);
	if (handle.IsErr()) {
		return;
	}

	opened[index]++;
	Result<TcpIp::TcpStatus> status = Host(index).StatusOf(handle.Value());
	VHAL_CHECK(status.IsOk());
	ForgetPartnerOf(entry);
	uint32 stream = nextStream;
	nextStream++;
	Record(entry, true, index, noConnection, handle.Value(), remote, status.Value().localPort, stream, 0U);
}


// A listener of a host is opened on its port, or closed. Once it is closed, its handle is stale: AcceptTcp and CloseTcpListener give notExist.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::ListenerStep() {
	std::size_t index = random.Below(2U);
	if (!listening[index]) {
		if (random.ChancePerThousand(300U)) {
			Result<TcpIp::TcpListener> listener = Host(index).ListenTcp(ListenPortOf(index));
			VHAL_CHECK(listener.IsOk());
			listeners[index] = listener.Value();
			listening[index] = true;
		}

		return;
	}

	if (random.ChancePerThousand(50U)) {
		TcpIp::TcpListener old = listeners[index];
		VHAL_CHECK_EQ(Host(index).CloseTcpListener(old), ResultStatus::ok);
		listening[index] = false;
		Result<TcpIp::TcpSocket> accepted = Host(index).AcceptTcp(old);
		VHAL_CHECK(accepted.IsErr());
		VHAL_CHECK_EQ(accepted.Error(), ResultStatus::notExist);
		VHAL_CHECK_EQ(Host(index).CloseTcpListener(old), ResultStatus::notExist);
	}
}


// A connection from a host to the listener of the other one. Its end is held by the connecting host, and it has no partner until AcceptOn gives
// it one: it is a lone end until then, and it receives nothing.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::OpenListenerPair() {
	std::size_t connecting = random.Below(2U);
	std::size_t target = 1U - connecting;
	if (!listening[target] || !hasAddress[connecting] || !hasAddress[target] || HeldCount(connecting) >= 2U || HeldCount(target) >= 2U) {
		return;
	}

	std::size_t first = FreeEntry(noConnection);
	if (first == noConnection) {
		return;
	}

	uint16 localPort = static_cast<uint16>(listenerPairPortBase + listenerPairCount % 64U);
	listenerPairCount++;
	TcpIp::TcpSocketSettings settings;
	settings.localPort = localPort;
	settings.noDelay = random.ChancePerThousand(200U);
	settings.connectTimeoutMs = random.ChancePerThousand(500U) ? 3000U : 8000U;
	settings.keepAliveMs = random.ChancePerThousand(300U) ? 2000U : 0U;
	Endpoint remote{ AddressOf(target), ListenPortOf(target) };
	Result<TcpIp::TcpSocket> handle = Host(connecting).ConnectTcp(remote, settings);
	if (handle.IsErr()) {
		VHAL_CHECK(IsConnectRefusal(handle.Error()));
		return;
	}

	opened[connecting]++;
	uint32 connectingStream = nextStream;
	uint32 targetStream = nextStream + 1U;
	nextStream += 2U;
	ForgetPartnerOf(first);
	Record(first, false, connecting, noConnection, handle.Value(), remote, localPort, connectingStream, targetStream);
}


// The listener of index takes one connection that waits. It becomes the end of the pair whose other end is held by the other host and connected to
// this listener, with the streams swapped. A connection that matches no such end has no stream to check, so it is let go at once.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::AcceptOn(std::size_t index) {
	if (!listening[index]) {
		return;
	}

	Result<TcpIp::TcpSocket> accepted = Host(index).AcceptTcp(listeners[index]);
	if (accepted.IsErr()) {
		VHAL_CHECK_EQ(accepted.Error(), ResultStatus::timeout);
		return;
	}

	Result<TcpIp::TcpStatus> status = Host(index).StatusOf(accepted.Value());
	VHAL_CHECK(status.IsOk());
	Endpoint peer = status.Value().peer;
	std::size_t awaiting = FindAwaitingEnd(index, peer);
	std::size_t entry = awaiting == noConnection ? noConnection : FreeEntry(awaiting);
	if (entry == noConnection) {
		VHAL_CHECK_EQ(Host(index).AbortTcp(accepted.Value()), ResultStatus::ok);
		return;
	}

	uint32 outgoingStream = connections[awaiting].incomingStream;
	uint32 incomingStream = connections[awaiting].outgoingStream;
	ForgetPartnerOf(entry);
	Record(entry, false, index, awaiting, accepted.Value(), peer, ListenPortOf(index), outgoingStream, incomingStream);
	connections[awaiting].partner = entry;
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::SendOnHeld() {
	std::size_t entry = RandomEntry(true);
	if (entry == noConnection) {
		return;
	}

	Connection& connection = connections[entry];
	std::size_t length = 1U + random.Below(maximumSendBytes);
	std::array<uint8, maximumSendBytes> bytes{};
	for (std::size_t index = 0U; index < length; index++) {
		bytes[index] = StreamByte(connection.outgoingStream, connection.sent + index);
	}

	Result<uint32> accepted = Host(connection.host).SendTcp(connection.handle, std::span<const uint8>(bytes.data(), length));
	if (accepted.IsErr()) {
		VHAL_CHECK(accepted.Error() != ResultStatus::notExist);
		return;
	}

	VHAL_CHECK(accepted.Value() <= length);
	connection.sent += accepted.Value();
}


// The bytes of a held connection are received and checked against the stream of its partner: each one is the byte at its place, and no more
// arrive than the partner has sent. A lone connection receives nothing.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::ReceiveOnHeld() {
	std::size_t entry = RandomEntry(true);
	if (entry == noConnection) {
		return;
	}

	Connection& connection = connections[entry];
	std::size_t capacity = 1U + random.Below(maximumReceiveBytes);
	std::array<uint8, maximumReceiveBytes> bytes{};
	Result<uint32> received = Host(connection.host).ReceiveTcp(connection.handle, std::span<uint8>(bytes.data(), capacity));
	if (received.IsErr()) {
		VHAL_CHECK(received.Error() != ResultStatus::notExist);
		return;
	}

	VHAL_CHECK(!connection.lone);
	for (std::size_t index = 0U; index < received.Value(); index++) {
		VHAL_CHECK(bytes[index] == StreamByte(connection.incomingStream, connection.received + index));
	}

	connection.received += received.Value();
	if (connection.partner != noConnection) {
		VHAL_CHECK(connection.received <= connections[connection.partner].sent);
	}
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::LetGoHeld() {
	std::size_t entry = RandomEntry(true);
	if (entry == noConnection) {
		return;
	}

	Connection& connection = connections[entry];
	ResultStatus status = random.ChancePerThousand(500U) ? Host(connection.host).CloseTcp(connection.handle) : Host(connection.host).AbortTcp(connection.handle);
	VHAL_CHECK_EQ(status, ResultStatus::ok);
	connection.held = false;
	connection.releasedMs = simulatedNowMs;
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::ShutdownHeld() {
	std::size_t entry = RandomEntry(true);
	if (entry == noConnection) {
		return;
	}

	Connection& connection = connections[entry];
	VHAL_CHECK(Host(connection.host).ShutdownTcp(connection.handle) != ResultStatus::notExist);
}


// Every call on a handle that was let go is refused with notExist, whichever function it is, and changes nothing.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::CallStale() {
	std::size_t entry = RandomEntry(false);
	if (entry == noConnection) {
		return;
	}

	Connection& connection = connections[entry];
	RandomHost<Ranges, FromAllocator>& host = Host(connection.host);
	std::array<uint8, 4U> bytes{};
	uint32 choice = random.Below(6U);
	if (choice == 0U) {
		Result<uint32> sent = host.SendTcp(connection.handle, bytes);
		VHAL_CHECK(sent.IsErr());
		VHAL_CHECK_EQ(sent.Error(), ResultStatus::notExist);
	} else if (choice == 1U) {
		Result<uint32> received = host.ReceiveTcp(connection.handle, bytes);
		VHAL_CHECK(received.IsErr());
		VHAL_CHECK_EQ(received.Error(), ResultStatus::notExist);
	} else if (choice == 2U) {
		VHAL_CHECK_EQ(host.ShutdownTcp(connection.handle), ResultStatus::notExist);
	} else if (choice == 3U) {
		VHAL_CHECK_EQ(host.CloseTcp(connection.handle), ResultStatus::notExist);
	} else if (choice == 4U) {
		VHAL_CHECK_EQ(host.AbortTcp(connection.handle), ResultStatus::notExist);
	} else {
		Result<TcpIp::TcpStatus> status = host.StatusOf(connection.handle);
		VHAL_CHECK(status.IsErr());
		VHAL_CHECK_EQ(status.Error(), ResultStatus::notExist);
	}
}


// The status of a held handle is read: it is valid, and its counts fit the rings. A stale handle reads notExist.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::CheckStatus() {
	std::size_t held = RandomEntry(true);
	if (held != noConnection) {
		Result<TcpIp::TcpStatus> status = Host(connections[held].host).StatusOf(connections[held].handle);
		VHAL_CHECK(status.IsOk());
		VHAL_CHECK(status.Value().readable <= 536U);
		VHAL_CHECK(status.Value().writable <= 536U);
	}

	std::size_t released = RandomEntry(false);
	if (released != noConnection) {
		Result<TcpIp::TcpStatus> status = Host(connections[released].host).StatusOf(connections[released].handle);
		VHAL_CHECK(status.IsErr());
		VHAL_CHECK_EQ(status.Error(), ResultStatus::notExist);
	}
}


// The offset that a random segment or ICMP error adds to a number of the other host: an edge of the window or of the 16-bit and 32-bit
// ranges most of the time, and any 32-bit number otherwise.
template <std::size_t Ranges, bool FromAllocator>
uint32 BasicRandomRun<Ranges, FromAllocator>::EdgeOffset() {
	static constexpr std::array<uint32, 10U> edges{ 0U, 1U, 0xFFFFFFFFU, 2U, 536U, 537U, 65535U, 65536U, 0x7FFFFFFFU, 0x80000000U };
	if (random.ChancePerThousand(200U)) {
		return random.Next();
	}

	return edges[random.Below(static_cast<uint32>(edges.size()))];
}


// A segment from the remote end of a live connection, or from a random remote one, with a valid checksum most of the time. Its flags, window,
// numbers, data and options are random. The numbers lie near the last ones that the other host sent, at the edges.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::InjectSegment() {
	std::size_t entry = RandomEntry(true);
	std::size_t index = 0U;
	Endpoint remote{ addressB, 5000U };
	uint16 localPort = 6000U;
	if (entry != noConnection) {
		index = connections[entry].host;
		remote = connections[entry].remote;
		localPort = connections[entry].localPort;
	} else {
		index = random.Below(2U);
		remote = Endpoint{ AddressOf(1U - index), static_cast<uint16>(5000U + random.Below(16U)) };
		localPort = static_cast<uint16>(6000U + random.Below(16U));
	}

	if (!hasAddress[index]) {
		return;
	}

	std::size_t peer = 1U - index;
	RawSegment segment;
	segment.sourcePort = remote.port;
	segment.destinationPort = localPort;
	segment.sequence = Counting(peer).lastSequence + EdgeOffset();
	segment.acknowledgment = Counting(peer).lastAcknowledgment + EdgeOffset();
	static constexpr std::array<uint8, 10U> flagChoices{ 0x10U, 0x18U, 0x11U, 0x02U, 0x12U, 0x04U, 0x14U, 0x01U, 0x00U, 0x16U };
	segment.flags = flagChoices[random.Below(static_cast<uint32>(flagChoices.size()))];
	static constexpr std::array<uint16, 6U> windows{ 0U, 1U, 535U, 536U, 537U, 65535U };
	segment.window = random.ChancePerThousand(300U) ? static_cast<uint16>(random.Next()) : windows[random.Below(static_cast<uint32>(windows.size()))];
	std::array<uint8, maximumDataBytes> dataBytes{};
	std::size_t dataLength = random.ChancePerThousand(400U) ? 0U : 1U + random.Below(static_cast<uint32>(maximumDataBytes));
	for (std::size_t position = 0U; position < dataLength; position++) {
		dataBytes[position] = static_cast<uint8>(random.Next());
	}

	segment.data = std::span<const uint8>(dataBytes.data(), dataLength);
	segment.optionsLength = 4U * random.Below(static_cast<uint32>(maximumOptionBytes / 4U + 1U));
	for (std::size_t position = 0U; position < maximumOptionBytes; position++) {
		segment.options[position] = static_cast<uint8>(random.Next());
	}

	segment.corrupt = random.ChancePerThousand(50U);
	std::array<uint8, maximumOptionBytes + 20U + maximumDataBytes> tcpBytes{};
	std::size_t length = EncodeRawSegment(segment, remote.address, AddressOf(index), tcpBytes);
	TestFrame frame = WrapIpv4(MacOf(peer), MacOf(index), remote.address, AddressOf(index), std::span<const uint8>(tcpBytes.data(), length), static_cast<uint16>(random.Next()));
	if (frame.length > 0U) {
		static_cast<void>(Wire(index).Inject(frame.View()));
	}
}


// A segment for an entry of the TIME-WAIT table, with random flags and its numbers near the edges that the entry checks. For an entry of the
// listener's port it is a SYN after RCV.NXT, which reopens the four-tuple when the listener has room.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::InjectTimeWaitSegment() {
	std::size_t index = random.Below(2U);
	if (!hasAddress[index]) {
		return;
	}

	const auto& entries = TcpIp::TcpMemoryTestAccess::TimeWaitEntries(Host(index));
	std::size_t chosen = random.Below(static_cast<uint32>(entries.size()));
	// Half of the injections aim at an entry of the listener's port, where a SYN reopens the four-tuple (RFC 6191). The others take any used entry.
	bool wantListenerPort = random.ChancePerThousand(500U);
	for (std::size_t probe = 0U; probe < entries.size(); probe++) {
		std::size_t candidate = (chosen + probe) % entries.size();
		if (entries[candidate].used && (!wantListenerPort || entries[candidate].localPort == ListenPortOf(index))) {
			chosen = candidate;
			break;
		}
	}

	const TcpIp::TcpTimeWaitEntry& entry = entries[chosen];
	if (!entry.used) {
		return;
	}

	Endpoint remote = entry.remote;
	uint16 localPort = entry.localPort;
	uint32 receiveNext = entry.receiveNext;
	uint32 sendNext = entry.sendNext;
	std::size_t peer = 1U - index;
	static constexpr std::array<uint32, 7U> sequenceOffsets{ 0xFFFFFFFFU, 0U, 1U, 2U, 535U, 536U, 537U };
	static constexpr std::array<uint32, 7U> acknowledgmentOffsets{ 0U, 0U, 1U, 0xFFFFFFFFU, 0xFFFF0001U, 0xFFFEFFFFU, 40000U };
	static constexpr std::array<uint8, 9U> flagChoices{ 0x02U, 0x12U, 0x10U, 0x11U, 0x04U, 0x14U, 0x18U, 0x01U, 0x00U };
	RawSegment segment;
	segment.sourcePort = remote.port;
	segment.destinationPort = localPort;
	segment.sequence = receiveNext + sequenceOffsets[random.Below(static_cast<uint32>(sequenceOffsets.size()))];
	segment.acknowledgment = sendNext + acknowledgmentOffsets[random.Below(static_cast<uint32>(acknowledgmentOffsets.size()))];
	segment.flags = flagChoices[random.Below(static_cast<uint32>(flagChoices.size()))];
	if (wantListenerPort) {
		// Accepts first, so that the listener has a place in its backlog for the SYN that reopens the entry.
		if (localPort == ListenPortOf(index)) {
			for (std::size_t accepting = 0U; accepting < 4U; accepting++) {
				AcceptOn(index);
			}
		}

		segment.flags = 0x02U;
		segment.sequence = receiveNext + 1U + random.Below(600U);
	}

	segment.window = random.ChancePerThousand(500U) ? 536U : 0U;
	std::array<uint8, maximumDataBytes> dataBytes{};
	std::size_t dataLength = random.ChancePerThousand(500U) ? 0U : 1U + random.Below(8U);
	for (std::size_t position = 0U; position < dataLength; position++) {
		dataBytes[position] = static_cast<uint8>(random.Next());
	}

	segment.data = std::span<const uint8>(dataBytes.data(), dataLength);
	segment.optionsLength = 0U;
	segment.corrupt = false;
	std::array<uint8, maximumOptionBytes + 20U + maximumDataBytes> tcpBytes{};
	std::size_t length = EncodeRawSegment(segment, remote.address, AddressOf(index), tcpBytes);
	TestFrame frame = WrapIpv4(MacOf(peer), MacOf(index), remote.address, AddressOf(index), std::span<const uint8>(tcpBytes.data(), length), static_cast<uint16>(random.Next()));
	if (frame.length > 0U) {
		static_cast<void>(Wire(index).Inject(frame.View()));
	}
}


// A SYN from a new port of the other host to the port of an open listener. Each one takes a place of the backlog while nobody accepts it, so
// the listener with a backlog of 1 refuses the second one (OpenFromSyn counts it as dropped), and the answer is a SYN,ACK to the new port.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::InjectListenerSyn() {
	std::size_t index = random.Below(2U);
	if (!hasAddress[index] || !listening[index]) {
		return;
	}

	std::size_t peer = 1U - index;
	RawSegment segment;
	segment.sourcePort = static_cast<uint16>(9000U + random.Below(32U));
	segment.destinationPort = ListenPortOf(index);
	segment.sequence = random.Next();
	segment.acknowledgment = 0U;
	segment.flags = 0x02U;
	segment.window = 536U;
	segment.data = std::span<const uint8>();
	segment.optionsLength = 0U;
	segment.corrupt = false;
	std::array<uint8, maximumOptionBytes + 20U + maximumDataBytes> tcpBytes{};
	Endpoint remote{ AddressOf(peer), segment.sourcePort };
	std::size_t length = EncodeRawSegment(segment, remote.address, AddressOf(index), tcpBytes);
	TestFrame frame = WrapIpv4(MacOf(peer), MacOf(index), remote.address, AddressOf(index), std::span<const uint8>(tcpBytes.data(), length), static_cast<uint16>(random.Next()));
	if (frame.length > 0U) {
		static_cast<void>(Wire(index).Inject(frame.View()));
	}
}


// A Destination Unreachable with a random code and next-hop MTU that quotes a segment of a live connection, the quoted sequence number lying
// near the last one that the host sent.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::InjectIcmp() {
	std::size_t entry = RandomEntry(true);
	if (entry == noConnection) {
		return;
	}

	const Connection& connection = connections[entry];
	std::size_t index = connection.host;
	if (!hasAddress[index]) {
		return;
	}

	std::size_t peer = 1U - index;
	static constexpr std::array<uint16, 6U> mtus{ 0U, 67U, 68U, 575U, 576U, 1500U };
	uint16 nextHopMtu = random.ChancePerThousand(200U) ? static_cast<uint16>(random.Next()) : mtus[random.Below(static_cast<uint32>(mtus.size()))];
	uint8 code = static_cast<uint8>(random.Below(7U));
	uint32 sequence = Counting(index).lastSequence + EdgeOffset();
	TestFrame frame = IcmpUnreachable(connection.remote.address, MacOf(peer), MacOf(index), AddressOf(index), code, nextHopMtu, AddressOf(index), connection.remote.address, connection.localPort, connection.remote.port, sequence);
	if (frame.length > 0U) {
		static_cast<void>(Wire(index).Inject(frame.View()));
	}
}


// The slots of one host, counted by connecting: a connect to the other host's discard port, which nothing answers, is refused with busy once
// every slot is held, and each connect that succeeds takes one slot. The connections are aborted, which frees their slots at once (in
// SYN-SENT no reset is sent). Every slot is then either held by a live handle, or it is free, or it belongs to a handle let go within the
// bound: so the number of free slots lies between 4 - held - released-within-bound and 4 - held.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::ProbeSlots(std::size_t index) {
	if (!hasAddress[index]) {
		return;
	}

	// The probe counts slots, so the allocators do not refuse during it: a refusal of memory is checked by CheckBlocks, not counted here.
	bool refusingA = memoryA.refusing;
	bool refusingB = memoryB.refusing;
	memoryA.refusing = false;
	memoryB.refusing = false;
	std::array<TcpIp::TcpSocket, hostSlotCount + 1U> probes{};
	std::size_t count = 0U;
	for (std::size_t attempt = 0U; attempt < hostSlotCount + 1U; attempt++) {
		Result<TcpIp::TcpSocket> probe = Host(index).ConnectTcp(Endpoint{ AddressOf(1U - index), discardPort });
		if (probe.IsErr()) {
			VHAL_CHECK_EQ(probe.Error(), ResultStatus::busy);
			break;
		}

		probes[count] = probe.Value();
		count++;
		opened[index]++;
	}

	for (std::size_t position = 0U; position < count; position++) {
		VHAL_CHECK_EQ(Host(index).AbortTcp(probes[position]), ResultStatus::ok);
	}

	memoryA.refusing = refusingA;
	memoryB.refusing = refusingB;
	std::size_t held = HeldCount(index);
	std::size_t young = YoungReleasedCount(index);
	VHAL_CHECK(count + held <= hostSlotCount);
	VHAL_CHECK(count + held + young + PendingBound(index) >= hostSlotCount);
}


// The faults of both wires. A frame passes two fault links, the sender's and the receiver's, and only the first one flips a bit: the checksum
// notices every single flip, and it misses some pairs of flips, which would put wrong bytes into a stream.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::SetFaults(bool on) {
	FaultRates received;
	if (on) {
		received.loss = 30U;
		received.duplicate = 20U;
		received.reorder = 20U;
	}

	FaultRates sent = received;
	sent.bitFlip = on ? 10U : 0U;
	faultA.SetSendRates(sent);
	faultA.SetReceiveRates(received);
	faultB.SetSendRates(sent);
	faultB.SetReceiveRates(received);
}


// The hosts are polled with the clock stopped, with no call of the application and on wires without faults. No timer fires and no new text comes, so
// the exchange ends by itself: a round in which neither host sends a segment. Two stacks that answer each other's ACKs would never reach it. A
// wire that loses frames would end such a chain, and hide it.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::CheckSilence() {
	SetFaults(false);
	bool silent = false;
	for (uint32 round = 0U; round < silenceRounds && !silent; round++) {
		std::size_t before = countingA.acceptedTcp + countingB.acceptedTcp;
		Host(0U).Poll();
		Host(1U).Poll();
		silent = countingA.acceptedTcp + countingB.acceptedTcp == before;
	}

	VHAL_CHECK(silent);
	SetFaults(true);
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::CheckCounters() {
	for (std::size_t index = 0U; index < 2U; index++) {
		TcpIp::TcpStatistics now = Host(index).GetTcpStatistics();
		// The connections that a listener opened count as well, so the statistics are at least the opens of the connect calls.
		VHAL_CHECK(now.connectionsOpened >= opened[index]);
		VHAL_CHECK(now.connectionsFailed <= now.connectionsOpened);
		VHAL_CHECK(now.segmentsRetransmitted <= now.segmentsSent);
		VHAL_CHECK(now.resetsReceived <= now.segmentsReceived);
		VHAL_CHECK(now.resetsSent <= now.segmentsSent);
		// Every TCP segment that the module gave to IPv4 and IPv4 took is either on the link, or dropped from the pending table, or the one
		// segment that waits in it: the pending table holds one frame by default, and no other frame of the run is pending.
		TcpIp::InterfaceStatistics statistics = Host(index).GetStatistics();
		VHAL_CHECK(now.segmentsSent >= Counting(index).acceptedTcp);
		VHAL_CHECK(now.segmentsSent <= Counting(index).acceptedTcp + statistics.pendingPacketsDropped + 1U);
		VHAL_CHECK(NotBelow(now, previous[index]));
		previous[index] = now;
	}
}


// The end of the run: the wires come up and the addresses are back, every held handle is let go, the clock runs 1200 s so that every bound
// passes, and every slot must be free. Once the bound has passed no segment goes out any more, so the stacks do not answer each other for ever.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::Drain() {
	memoryA.refusing = false;
	memoryB.refusing = false;
	for (std::size_t index = 0U; index < 2U; index++) {
		if (linkDownIn[index] > 0U) {
			linkDownIn[index] = 0U;
			Wire(index).SetUp(true);
		}

		if (restoreIn[index] > 0U) {
			restoreIn[index] = 0U;
			RestoreAddress(index);
		}
	}

	for (std::size_t entry = 0U; entry < connectionCapacity; entry++) {
		Connection& connection = connections[entry];
		if (connection.used && connection.held) {
			VHAL_CHECK_EQ(Host(connection.host).CloseTcp(connection.handle), ResultStatus::ok);
			connection.held = false;
			connection.releasedMs = simulatedNowMs;
		}
	}

	for (std::size_t index = 0U; index < 2U; index++) {
		if (listening[index]) {
			VHAL_CHECK_EQ(Host(index).CloseTcpListener(listeners[index]), ResultStatus::ok);
			listening[index] = false;
		}
	}

	std::array<std::size_t, 2U> sentAtTheBound{};
	for (uint32 round = 0U; round < 1200U; round++) {
		if (round == quietRound) {
			sentAtTheBound = { countingA.acceptedTcp, countingB.acceptedTcp };
		}

		simulatedNowMs += 1000U;
		Host(0U).Poll();
		Host(1U).Poll();
	}

	VHAL_CHECK_EQ(countingA.acceptedTcp, sentAtTheBound[0U]);
	VHAL_CHECK_EQ(countingB.acceptedTcp, sentAtTheBound[1U]);
	ProbeSlots(0U);
	ProbeSlots(1U);
	CheckCounters();
	VHAL_CHECK_EQ(HeldCount(0U), 0U);
	VHAL_CHECK_EQ(HeldCount(1U), 0U);
	VHAL_CHECK_EQ(memoryA.live.size(), 0U);
	VHAL_CHECK_EQ(memoryB.live.size(), 0U);
	VHAL_CHECK_EQ(memoryA.invalidReleases + memoryB.invalidReleases, 0U);
}


// A free entry: one that no handle holds and whose handle, if it had one, was let go before the bound.
template <std::size_t Ranges, bool FromAllocator>
std::size_t BasicRandomRun<Ranges, FromAllocator>::FreeEntry(std::size_t excluded) {
	std::size_t start = random.Below(connectionCapacity);
	for (std::size_t offset = 0U; offset < connectionCapacity; offset++) {
		std::size_t index = (start + offset) % connectionCapacity;
		const Connection& connection = connections[index];
		if (index == excluded || connection.held) {
			continue;
		}

		if (!connection.used || Ticks::Elapsed(simulatedNowMs, connection.releasedMs, probeBoundMs)) {
			return index;
		}
	}

	return noConnection;
}


// A random entry that is held (wantHeld) or let go, or noConnection after a few tries. A held entry is a pair's end in 4 of 5 calls, so the
// data goes where it can arrive; the other calls reach a lone connection, which only refuses and resets.
template <std::size_t Ranges, bool FromAllocator>
std::size_t BasicRandomRun<Ranges, FromAllocator>::RandomEntry(bool wantHeld) {
	bool wantPair = wantHeld && random.ChancePerThousand(800U);
	for (std::size_t attempt = 0U; attempt < 64U; attempt++) {
		std::size_t index = random.Below(connectionCapacity);
		const Connection& connection = connections[index];
		if (connection.used && connection.held == wantHeld && (!wantPair || !connection.lone)) {
			return index;
		}
	}

	return noConnection;
}


// The entries that name index as their partner lose the name, since index is given to another connection.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::ForgetPartnerOf(std::size_t index) {
	for (Connection& connection : connections) {
		if (connection.partner == index) {
			connection.partner = noConnection;
		}
	}
}


template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::Record(std::size_t index, bool lone, std::size_t host, std::size_t partner, const TcpIp::TcpSocket& handle, Endpoint remote, uint16 localPort, uint32 outgoingStream, uint32 incomingStream) {
	Connection& connection = connections[index];
	connection.used = true;
	connection.held = true;
	connection.lone = lone;
	connection.host = host;
	connection.partner = partner;
	connection.handle = handle;
	connection.remote = remote;
	connection.localPort = localPort;
	connection.outgoingStream = outgoingStream;
	connection.incomingStream = incomingStream;
	connection.sent = 0U;
	connection.received = 0U;
	connection.releasedMs = 0U;
}


template <std::size_t Ranges, bool FromAllocator>
std::size_t BasicRandomRun<Ranges, FromAllocator>::HeldCount(std::size_t index) const {
	std::size_t count = 0U;
	for (const Connection& connection : connections) {
		if (connection.used && connection.held && connection.host == index) {
			count++;
		}
	}

	return count;
}


// The handles let go of this host that are younger than the bound: their slots may still be busy.
template <std::size_t Ranges, bool FromAllocator>
std::size_t BasicRandomRun<Ranges, FromAllocator>::YoungReleasedCount(std::size_t index) const {
	std::size_t count = 0U;
	for (const Connection& connection : connections) {
		if (connection.used && !connection.held && connection.host == index && !Ticks::Elapsed(simulatedNowMs, connection.releasedMs, probeBoundMs)) {
			count++;
		}
	}

	return count;
}


template <std::size_t Ranges, bool FromAllocator>
Ipv4Address BasicRandomRun<Ranges, FromAllocator>::AddressOf(std::size_t index) const {
	return index == 0U ? addressA : addressB;
}


template <std::size_t Ranges, bool FromAllocator>
MacAddress BasicRandomRun<Ranges, FromAllocator>::MacOf(std::size_t index) const {
	return index == 0U ? macA : macB;
}


template <std::size_t Ranges, bool FromAllocator>
uint16 BasicRandomRun<Ranges, FromAllocator>::ListenPortOf(std::size_t index) const {
	return static_cast<uint16>(listenerPortBase + index);
}


// The connections that a listener of the host may hold while nobody has accepted them: the backlog, while the listener is open. A closed listener
// has none, since its connections were reset.
template <std::size_t Ranges, bool FromAllocator>
uint32 BasicRandomRun<Ranges, FromAllocator>::PendingBound(std::size_t index) const {
	return listening[index] ? listenerBacklog : 0U;
}


// The held end of the other host that waits for the listener of index: it has no partner, and it connected from the port that the peer names.
template <std::size_t Ranges, bool FromAllocator>
std::size_t BasicRandomRun<Ranges, FromAllocator>::FindAwaitingEnd(std::size_t index, Endpoint peer) const {
	Endpoint listened{ AddressOf(index), ListenPortOf(index) };
	for (std::size_t entry = 0U; entry < connectionCapacity; entry++) {
		const Connection& connection = connections[entry];
		if (connection.used && connection.held && connection.host == 1U - index && connection.partner == noConnection && !connection.lone && connection.localPort == peer.port && connection.remote == listened) {
			return entry;
		}
	}

	return noConnection;
}


template <std::size_t Ranges, bool FromAllocator>
RandomHost<Ranges, FromAllocator>& BasicRandomRun<Ranges, FromAllocator>::Host(std::size_t index) {
	return index == 0U ? hostA : hostB;
}


template <std::size_t Ranges, bool FromAllocator>
SimulatedLink& BasicRandomRun<Ranges, FromAllocator>::Wire(std::size_t index) {
	return index == 0U ? wireA : wireB;
}


template <std::size_t Ranges, bool FromAllocator>
CountingLink& BasicRandomRun<Ranges, FromAllocator>::Counting(std::size_t index) {
	return index == 0U ? countingA : countingB;
}


// The memory after a step, with the allocators of the run: a free slot holds no blocks, every busy slot holds its two, and each allocator's live
// blocks are exactly those two per busy slot of its host. A batch of frames is inside one step, so this holds between the steps.
template <std::size_t Ranges, bool FromAllocator>
void BasicRandomRun<Ranges, FromAllocator>::CheckBlocks() {
	std::size_t busy = 0U;
	std::size_t holding = 0U;
	std::size_t freeHolding = 0U;
	TcpIp::TcpMemoryTestAccess::Count(hostA, busy, holding, freeHolding);
	VHAL_CHECK_EQ(freeHolding, 0U);
	VHAL_CHECK_EQ(holding, busy);
	VHAL_CHECK_EQ(memoryA.live.size(), 2U * holding);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::FreeSlotsWithRings(hostA), 0U);

	TcpIp::TcpMemoryTestAccess::Count(hostB, busy, holding, freeHolding);
	VHAL_CHECK_EQ(freeHolding, 0U);
	VHAL_CHECK_EQ(holding, busy);
	VHAL_CHECK_EQ(memoryB.live.size(), 2U * holding);
	VHAL_CHECK_EQ(TcpIp::TcpMemoryTestAccess::FreeSlotsWithRings(hostB), 0U);
}


// A connect that the run accepts as refused: no free slot, a port in use, and, when the rings come from an allocator, no memory for them.
template <std::size_t Ranges, bool FromAllocator>
bool BasicRandomRun<Ranges, FromAllocator>::IsConnectRefusal(ResultStatus status) const {
	return status == ResultStatus::busy || status == ResultStatus::addressAlreadyInUse || (FromAllocator && status == ResultStatus::outOfMemory);
}


// One run of one seed, from the start near the wrap of 2^32 ms.
template <std::size_t Ranges, bool FromAllocator>
static void RunSeed(uint32 seed, std::size_t steps) {
	BasicRandomRun<Ranges, FromAllocator> run(seed);
	run.Execute(steps);
}


// The three seeds without TcpOutOfOrder, and the same three with it at both ends. One end alone is not in this test: both hosts share one type.
// The last three have the rings from an allocator that refuses now and then, and check the memory after every step (CheckBlocks).
int main() {
	RunSeed<0U, false>(0x1234567U, 60000U);
	RunSeed<0U, false>(0x2545F491U, 60000U);
	RunSeed<0U, false>(0x9E3779B9U, 60000U);
	RunSeed<4U, false>(0x1234567U, 60000U);
	RunSeed<4U, false>(0x2545F491U, 60000U);
	RunSeed<4U, false>(0x9E3779B9U, 60000U);
	RunSeed<0U, true>(0x1234567U, 60000U);
	RunSeed<0U, true>(0x9E3779B9U, 60000U);
	RunSeed<4U, true>(0x2545F491U, 60000U);
	return VhalCheck::Finish("TestInterfaceTcpRandom");
}
