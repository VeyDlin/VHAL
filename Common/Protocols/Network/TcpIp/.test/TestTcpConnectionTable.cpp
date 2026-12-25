#include "TcpConnectionTestSupport.h"
#include <VhalCheck.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpConnectionTable.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpListenerTable.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Protocols/Network/TcpIp/TcpTimeWaitTable.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>


// The table of the connections: the slots and their handles, the lookup by remote end and local port, the free rule, the choice of the
// local port (RFC 6056 section 3.3.3, algorithm 3) and of the initial sequence number (RFC 6528 section 3), and the builder's settings of
// Tcp(). The expected values were worked out with a SipHash-2-4 implementation written apart from SipHash.h, which was checked against the
// 64 reference vectors of https://github.com/veorq/SipHash first. No expected value is taken from the code under test.
//
// The inputs of the hashes are, in network byte order: the ISN input is 01, the local address, the remote address, the local port and the
// remote port (13 bytes); the port input is 02, the local address, the remote address and the remote port (11 bytes). The offset of algorithm 3
// and the ISN are the low 32 bits of the hash. The secret of the tests is the bytes 00 to 0F, as the reference vectors use it: TestRandom gives
// the four words of it in order, little-endian, and counts its calls.
using TcpIp::InterfaceBuilder;
using TcpIp::TcpConnection;
using TcpIp::TcpConnectionTable;
using TcpIp::TcpSegment;
using TcpIp::TcpSocket;
using TcpIp::TcpSocketSettings;
using TcpIp::TcpState;
using TcpIp::TcpStatistics;
using TcpConnectionTest::Peer;
using TcpConnectionTest::ourEndpoint;
using TcpConnectionTest::peerEndpoint;


// The number of times TestRandom was called. A test sets it to zero before it starts.
static uint32 randomCalls = 0U;


static uint32 TestRandom() {
	static constexpr std::array<uint32, 4> words{ 0x03020100U, 0x07060504U, 0x0B0A0908U, 0x0F0E0D0CU };
	uint32 word = words[randomCalls % 4U];
	randomCalls++;
	return word;
}


static uint32 TestNow() {
	return 0U;
}


// A table with 64-byte rings whose Claim takes the local port and the remote end, as the tests of the slots write it: the handle, or an invalid
// one when the table is full. The rings of the claim are the table's own, so the sizes are the table's.
template <std::size_t Slots>
struct SizedTable : public TcpConnectionTable<Slots, 64U, 64U, &TestRandom> {
	TcpSocket Claim(uint16 localPort, Endpoint remote) {
		Result<TcpSocket> claimed = TcpConnectionTable<Slots, 64U, 64U, &TestRandom>::Claim(localPort, remote, 64U, 64U);
		return claimed.IsOk() ? claimed.Value() : TcpSocket{};
	}
};


using Table = SizedTable<4U>;
using OneSlotTable = SizedTable<1U>;


// The local address of the tests is 10.200.0.2. The remote ends are 10.200.0.1 and 10.200.0.3, both on port 5001.
static constexpr Ipv4Address localAddress(10, 200, 0, 2);
static constexpr Endpoint remoteOne{ Ipv4Address(10, 200, 0, 1), 5001 };
static constexpr Endpoint remoteTwo{ Ipv4Address(10, 200, 0, 3), 5001 };


// The offset of algorithm 3 for the local address 10.200.0.2 and remoteOne is 3718601738, the low 32 bits of the hash over 02, 0A C8 00 02,
// 0A C8 00 01 and 13 89. The port is 49152 plus (counter + offset) mod 16384, so the first three choices for remoteOne are 56330, 56331 and
// 56332. The draw of the secret is the first thing a connection does, so the four words are read then and not before.
static void FirstPortIsChosenAfterTheSecretIsDrawn() {
	randomCalls = 0U;
	Table table;
	VHAL_CHECK_EQ(randomCalls, 0U);
	uint16 port = table.ChooseLocalPort(localAddress, remoteOne);
	VHAL_CHECK_EQ(port, 56330U);
	VHAL_CHECK_EQ(randomCalls, 4U);
}


// The secret is drawn once: the initial sequence number and the later ports do not draw again.
static void SecretIsDrawnOnlyOnce() {
	randomCalls = 0U;
	Table table;
	table.ChooseLocalPort(localAddress, remoteOne);
	table.ChooseInitialSequence(localAddress, 50000U, remoteOne, 1000U);
	table.ChooseLocalPort(localAddress, remoteTwo);
	VHAL_CHECK_EQ(randomCalls, 4U);
}


// Algorithm 3 counts next_ephemeral up for each candidate, so the next choice for the same remote end is the next port: 56330, 56331 and
// 56332 when each chosen port is claimed (RFC 6056 section 3.3.3).
static void ConsecutivePortsForOneRemoteEnd() {
	randomCalls = 0U;
	Table table;
	uint16 first = table.ChooseLocalPort(localAddress, remoteOne);
	VHAL_CHECK_EQ(first, 56330U);
	VHAL_CHECK(table.Claim(first, remoteOne).IsValid());
	uint16 second = table.ChooseLocalPort(localAddress, remoteOne);
	VHAL_CHECK_EQ(second, 56331U);
	VHAL_CHECK(table.Claim(second, remoteOne).IsValid());
	uint16 third = table.ChooseLocalPort(localAddress, remoteOne);
	VHAL_CHECK_EQ(third, 56332U);
}


// A port that a claimed slot has with the same remote end is skipped: the port 56330 is in use with remoteOne, so the choice moves on to
// 56331 (RFC 6056 section 3.3.3, the check_suitable_port of algorithm 3).
static void PortInUseWithTheSameRemoteEndIsSkipped() {
	randomCalls = 0U;
	Table table;
	VHAL_CHECK(table.Claim(56330U, remoteOne).IsValid());
	uint16 port = table.ChooseLocalPort(localAddress, remoteOne);
	VHAL_CHECK_EQ(port, 56331U);
}


// A port in use with another remote end is not skipped: the port 56330 that remoteTwo holds is the choice for remoteOne.
static void PortInUseWithAnotherRemoteEndIsNotSkipped() {
	randomCalls = 0U;
	Table table;
	VHAL_CHECK(table.Claim(56330U, remoteTwo).IsValid());
	uint16 port = table.ChooseLocalPort(localAddress, remoteOne);
	VHAL_CHECK_EQ(port, 56330U);
}


// Four ports in a row are in use with remoteOne (56330 to 56333), so the choice goes on to 56334, the fifth candidate.
static void SeveralUsedPortsAreAllSkipped() {
	randomCalls = 0U;
	Table table;
	for (uint16 port = 56330U; port <= 56333U; port++) {
		VHAL_CHECK(table.Claim(port, remoteOne).IsValid());
	}

	uint16 port = table.ChooseLocalPort(localAddress, remoteOne);
	VHAL_CHECK_EQ(port, 56334U);
}


// A given port is in use only with the same remote end: PortInUse holds for 50000 with remoteOne, and not for remoteTwo, nor for 50001 with
// remoteOne.
static void PortInUseNeedsTheSameRemoteEnd() {
	Table table;
	VHAL_CHECK(!table.PortInUse(50000U, remoteOne));
	VHAL_CHECK(table.Claim(50000U, remoteOne).IsValid());
	VHAL_CHECK(table.PortInUse(50000U, remoteOne));
	VHAL_CHECK(!table.PortInUse(50000U, remoteTwo));
	VHAL_CHECK(!table.PortInUse(50001U, remoteOne));
}


// The search over the whole range: every ephemeral port of 49152 to 65535 is in use but 65535, so the search goes on until it reaches 65535.
// With the offset 3718601738 (7178 modulo 16384) that is the candidate 9206 of the counter: 9205 candidates are taken before it. The bitmap
// stands for the ports in use with one remote end; the search takes it through a predicate.
static void EveryEphemeralPortButOneInUse() {
	static std::array<bool, 16384U> taken{};
	taken.fill(true);
	taken[16383U] = false;
	uint32 next = 0U;
	uint16 port = Table::SearchEphemeralPort(3718601738U, next, [](uint16 candidate) -> bool {
		return taken[candidate - 49152U];
	});
	VHAL_CHECK_EQ(port, 65535U);
	VHAL_CHECK_EQ(next, 9206U);
}


// The initial sequence number (RFC 6528 section 3): with the local port 50000, the remote end 10.200.0.1:5001 and the time 1000 ms, the
// timer is 1000 * 250 = 250000 and the hash is 1241041557 - 250000 = 1240791557. The script gives the sum 1241041557.
static void InitialSequenceIsTimerPlusKeyedHash() {
	randomCalls = 0U;
	Table table;
	VHAL_CHECK_EQ(table.ChooseInitialSequence(localAddress, 50000U, remoteOne, 1000U), 1241041557U);
}


// The timer counts 4 microseconds, so one millisecond is 250 ticks: the next millisecond gives the number 250 further on.
static void InitialSequenceAdvancesWithTheTimer() {
	randomCalls = 0U;
	Table table;
	uint32 first = table.ChooseInitialSequence(localAddress, 50000U, remoteOne, 1000U);
	uint32 second = table.ChooseInitialSequence(localAddress, 50000U, remoteOne, 1001U);
	VHAL_CHECK_EQ(first, 1241041557U);
	VHAL_CHECK_EQ(second, 1241041807U);
	VHAL_CHECK_EQ(second - first, 250U);
}


// The hash depends on the remote end and on the local port: the script gives 1910192901 for remoteTwo and 3700194361 for the local port
// 50001 with remoteOne, both at 1000 ms.
static void InitialSequenceDependsOnTheEnds() {
	randomCalls = 0U;
	Table table;
	VHAL_CHECK_EQ(table.ChooseInitialSequence(localAddress, 50000U, remoteTwo, 1000U), 1910192901U);
	VHAL_CHECK_EQ(table.ChooseInitialSequence(localAddress, 50001U, remoteOne, 1000U), 3700194361U);
}


// The timer wraps as the 32-bit clock does: 20000000 ms is 5000000000 ticks, which is 705032704 modulo 2^32, and the number is 1945824261.
static void InitialSequenceTimerWraps() {
	randomCalls = 0U;
	Table table;
	VHAL_CHECK_EQ(table.ChooseInitialSequence(localAddress, 50000U, remoteOne, 20000000U), 1945824261U);
}


// Claim gives the first free slot, and no more handles than there are slots.
static void ClaimGivesTheFirstFreeSlot() {
	Table table;
	TcpSocket first = table.Claim(40000U, peerEndpoint);
	TcpSocket second = table.Claim(40001U, peerEndpoint);
	TcpSocket third = table.Claim(40002U, peerEndpoint);
	TcpSocket fourth = table.Claim(40003U, peerEndpoint);
	VHAL_CHECK_EQ(first.index, 0U);
	VHAL_CHECK_EQ(second.index, 1U);
	VHAL_CHECK_EQ(third.index, 2U);
	VHAL_CHECK_EQ(fourth.index, 3U);
	VHAL_CHECK(!table.Claim(40004U, peerEndpoint).IsValid());
}


// A connection that was never opened is free once its handle is let go, so the slot is claimed again. The old handle is stale, and the new
// one has another generation.
static void ReleasedUnopenedSlotIsReused() {
	Table table;
	TcpSocket first = table.Claim(40000U, peerEndpoint);
	VHAL_CHECK(table.Release(first));
	VHAL_CHECK(table.Resolve(first) == nullptr);
	TcpSocket again = table.Claim(40000U, peerEndpoint);
	VHAL_CHECK_EQ(again.index, 0U);
	VHAL_CHECK(again.generation != first.generation);
	VHAL_CHECK(table.Resolve(again) != nullptr);
}


// A connection that failed keeps its slot and its error until the handle is let go: the second claim takes the second slot, and the first
// slot is free only after Release.
static void FailedConnectionKeepsItsSlot() {
	OneSlotTable table;
	TcpSocket first = table.Claim(40000U, peerEndpoint);
	table.Resolve(first)->connection.OpenActive(ourEndpoint, peerEndpoint, 1000U, 1460U, TcpSocketSettings(), TcpConnection::TcpLimits(), 0U);
	table.Resolve(first)->connection.Fail(ResultStatus::connectionRefused);
	VHAL_CHECK(!table.IsFree(0U));
	VHAL_CHECK(!table.Claim(40001U, peerEndpoint).IsValid());
	VHAL_CHECK(table.Release(first));
	VHAL_CHECK(table.IsFree(0U));
	TcpSocket second = table.Claim(40001U, peerEndpoint);
	VHAL_CHECK_EQ(second.index, 0U);
}


// An opened connection that is released while it waits for its SYN,ACK closes at once (RFC 9293 section 3.10.4, the close in SYN-SENT), and
// its slot is free when the handle is let go too.
static void OpenedConnectionIsFreeOnceReleased() {
	OneSlotTable table;
	TcpSocket handle = table.Claim(40000U, peerEndpoint);
	TcpConnection& connection = table.Resolve(handle)->connection;
	connection.OpenActive(ourEndpoint, peerEndpoint, 1000U, 1460U, TcpSocketSettings(), TcpConnection::TcpLimits(), 0U);
	connection.Release(0U);
	VHAL_CHECK(connection.State() == TcpState::closed);
	VHAL_CHECK(!table.IsFree(0U));
	VHAL_CHECK(table.Release(handle));
	VHAL_CHECK(table.IsFree(0U));
}


// A reset that waits in the slot keeps it: a connection that was established and then released with unread bytes has a RST pending. The
// slot is free only when NextSegment has given the RST and Sent has taken it (RFC 9293 section 3.10.7.1 for the reset, RFC 1122 4.2.2.13).
static void ResetWaitsInTheSlotUntilItIsSent() {
	OneSlotTable table;
	TcpSocket handle = table.Claim(40000U, peerEndpoint);
	TcpConnection& connection = table.Resolve(handle)->connection;
	connection.OpenActive(ourEndpoint, peerEndpoint, 1000U, 1460U, TcpSocketSettings(), TcpConnection::TcpLimits(), 0U);
	TcpConnection::TcpOutgoing syn;
	VHAL_CHECK(connection.NextSegment(0U, syn));
	connection.Sent(syn, 0U);

	Peer peer;
	TcpSegment reset;
	VHAL_CHECK(!connection.Arrive(peer.Segment(TcpSegment::flagSyn | TcpSegment::flagAcknowledge, 5000U, 1001U, "", 8192U, 1460U), 0U, reset));
	VHAL_CHECK(connection.State() == TcpState::established);
	VHAL_CHECK(!connection.Arrive(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U, "x"), 0U, reset));

	connection.Release(0U);
	VHAL_CHECK(connection.ResetPending());
	VHAL_CHECK(table.Release(handle));
	VHAL_CHECK(!table.IsFree(0U));

	TcpConnection::TcpOutgoing outgoing;
	VHAL_CHECK(connection.NextSegment(0U, outgoing));
	VHAL_CHECK(outgoing.header.Has(TcpSegment::flagReset));
	connection.Sent(outgoing, 0U);
	VHAL_CHECK(table.IsFree(0U));
}


// The lookup finds the slot by its remote end and its local port, and only while the slot is not free.
static void FindConnectionNeedsTheEndsAndAUsedSlot() {
	Table table;
	VHAL_CHECK(table.Claim(40000U, peerEndpoint).IsValid());
	VHAL_CHECK_EQ(table.FindConnection(peerEndpoint, 40000U), 0U);
	VHAL_CHECK_EQ(table.FindConnection(remoteTwo, 40000U), Table::noConnection);
	VHAL_CHECK_EQ(table.FindConnection(peerEndpoint, 40001U), Table::noConnection);
	VHAL_CHECK(!table.Release(TcpSocket{ 0U, 7U }));
	TcpSocket handle = table.Claim(40001U, peerEndpoint);
	VHAL_CHECK(table.Release(handle));
	VHAL_CHECK_EQ(table.FindConnection(peerEndpoint, 40001U), Table::noConnection);
}


// The generation never is 0 and wraps from 65535 to 1 (the generation of UdpSocketTable.h). Each claim and each release moves it, so the
// 32768th claim has 65535, its release wraps to 1, and the next claim has 2.
static void GenerationWrapsPast65535WithoutZero() {
	OneSlotTable table;
	TcpSocket handle;
	for (uint32 cycle = 0U; cycle < 32767U; cycle++) {
		handle = table.Claim(40000U, peerEndpoint);
		VHAL_CHECK(handle.IsValid());
		VHAL_CHECK(table.Release(handle));
	}

	handle = table.Claim(40000U, peerEndpoint);
	VHAL_CHECK_EQ(handle.generation, 65535U);
	VHAL_CHECK(table.Release(handle));
	VHAL_CHECK_EQ(table.slots[0].generation, 1U);
	TcpSocket next = table.Claim(40000U, peerEndpoint);
	VHAL_CHECK_EQ(next.generation, 2U);
}


// The quoted sequence number of an ICMP error (RFC 5927 section 4.1), answered by TcpConnection: SND.UNA <= SEQ < sendMaximum. Here the
// connection is established with SND.UNA 1001, and four bytes are sent, so sendMaximum is 1005. A number 1005 or 1000 is outside, and it
// moves out of range again when the peer acknowledges the four bytes.
static void QuotedSequenceIsInFlightOnly() {
	OneSlotTable table;
	TcpSocket handle = table.Claim(40000U, peerEndpoint);
	TcpConnection& connection = table.Resolve(handle)->connection;
	connection.OpenActive(ourEndpoint, peerEndpoint, 1000U, 1460U, TcpSocketSettings(), TcpConnection::TcpLimits(), 0U);
	TcpConnection::TcpOutgoing syn;
	VHAL_CHECK(connection.NextSegment(0U, syn));
	connection.Sent(syn, 0U);

	Peer peer;
	TcpSegment reset;
	VHAL_CHECK(!connection.Arrive(peer.Segment(TcpSegment::flagSyn | TcpSegment::flagAcknowledge, 5000U, 1001U, "", 8192U, 1460U), 0U, reset));
	std::array<uint8, 4> text{ 'a', 'b', 'c', 'd' };
	VHAL_CHECK(connection.Send(text).IsOk());
	TcpConnection::TcpOutgoing outgoing;
	while (connection.NextSegment(0U, outgoing)) {
		connection.Sent(outgoing, 0U);
	}

	VHAL_CHECK(connection.QuotedSequenceInFlight(1001U));
	VHAL_CHECK(connection.QuotedSequenceInFlight(1004U));
	VHAL_CHECK(!connection.QuotedSequenceInFlight(1005U));
	VHAL_CHECK(!connection.QuotedSequenceInFlight(1000U));
	VHAL_CHECK(!connection.Arrive(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1005U), 0U, reset));
	VHAL_CHECK(!connection.QuotedSequenceInFlight(1004U));
	VHAL_CHECK(!connection.QuotedSequenceInFlight(1005U));
}


// The builder's settings of Tcp(): the values given, and the defaults of the wiki page (1 connection, 2048-byte rings, 1000 ms minimum
// retransmission time-out, 30000 ms maximum segment lifetime, and 100000 ms give-up time).
static void BuilderKeepsTheTcpSettings() {
	static constexpr InterfaceBuilder given = InterfaceBuilder().Clock<&TestNow>().Random<&TestRandom>().Tcp(2U, 1024U, 1536U).TcpMinimumRetransmitMs(500U).TcpMaximumSegmentLifetimeMs(60000U).TcpGiveUpMs(5000U);
	VHAL_CHECK(given.Check());
	VHAL_CHECK_EQ(given.GetSettings().tcpConnections, 2U);
	VHAL_CHECK_EQ(given.GetSettings().tcpSendBytes, 1024U);
	VHAL_CHECK_EQ(given.GetSettings().tcpReceiveBytes, 1536U);
	VHAL_CHECK_EQ(given.GetSettings().tcpMinimumRetransmitMs, 500U);
	VHAL_CHECK_EQ(given.GetSettings().tcpMaximumSegmentLifetimeMs, 60000U);
	VHAL_CHECK_EQ(given.GetSettings().tcpGiveUpMs, 5000U);

	static constexpr InterfaceBuilder defaults = InterfaceBuilder().Clock<&TestNow>().Random<&TestRandom>().Tcp();
	VHAL_CHECK(defaults.Check());
	VHAL_CHECK_EQ(defaults.GetSettings().tcpConnections, 1U);
	VHAL_CHECK_EQ(defaults.GetSettings().tcpSendBytes, 2048U);
	VHAL_CHECK_EQ(defaults.GetSettings().tcpReceiveBytes, 2048U);
	VHAL_CHECK_EQ(defaults.GetSettings().tcpMinimumRetransmitMs, 1000U);
	VHAL_CHECK_EQ(defaults.GetSettings().tcpMaximumSegmentLifetimeMs, 30000U);
	VHAL_CHECK_EQ(defaults.GetSettings().tcpGiveUpMs, 100000U);

	static constexpr InterfaceBuilder without = InterfaceBuilder().Clock<&TestNow>();
	VHAL_CHECK_EQ(without.GetSettings().tcpConnections, 0U);
}


// The settings and the counters of TcpSocket.h: a caller's local port is 0 unless it gives one, and the counters of the challenge ACKs are
// gone, since the connection keeps no counters (the limit of RFC 5961 section 7 is per connection and is not counted).
template <typename Statistics>
concept HasChallengeCounter = requires(Statistics statistics) {
	statistics.challengeAcknowledgmentsSent;
};


static void SettingsAndCountersOfTheSocketModule() {
	TcpSocketSettings settings;
	VHAL_CHECK_EQ(settings.localPort, 0U);
	static_assert(!HasChallengeCounter<TcpStatistics>);
}


// A slot that is free holds no port: once its handle is let go and its connection closed, the same local port with the same remote end is free
// again, for PortInUse and for the lookup (the rule of a free slot in TcpConnectionTable.h).
static void FreeSlotDoesNotHoldItsPort() {
	Table table;
	TcpSocket handle = table.Claim(50000U, remoteOne);
	VHAL_CHECK(table.PortInUse(50000U, remoteOne));
	VHAL_CHECK(table.Release(handle));
	VHAL_CHECK(!table.PortInUse(50000U, remoteOne));
	VHAL_CHECK(!table.PortUsed(50000U));
	VHAL_CHECK_EQ(table.FindConnection(remoteOne, 50000U), Table::noConnection);
	TcpSocket again = table.Claim(50000U, remoteOne);
	VHAL_CHECK(again.IsValid());
	VHAL_CHECK(table.PortInUse(50000U, remoteOne));
}


// The builder accepts each limit of Tcp() and of the TCP timing settings at its end: 32 connections, rings of 536 and of 65535 bytes, a transmit
// buffer of 590 bytes, a retransmission time-out of 200 and of 60000 ms, a lifetime of 1 ms, and a give-up time of the largest interval. A value
// past a limit is refused at compile time (BuilderErrors), so each of these is a constant expression that the build checks.
static constexpr InterfaceBuilder mostConnections = InterfaceBuilder().Clock<&TestNow>().Random<&TestRandom>().Tcp(32U, 536U, 536U).TransmitBufferSize(590U);
static constexpr InterfaceBuilder largestRings = InterfaceBuilder().Clock<&TestNow>().Random<&TestRandom>().Tcp(1U, 65535U, 65535U).TransmitBufferSize(590U);
static constexpr InterfaceBuilder shortestTimes = InterfaceBuilder().Clock<&TestNow>().Random<&TestRandom>().Tcp().TransmitBufferSize(590U).TcpMinimumRetransmitMs(200U).TcpMaximumSegmentLifetimeMs(1U).TcpGiveUpMs(1000U);
static constexpr InterfaceBuilder longestTimes = InterfaceBuilder().Clock<&TestNow>().Random<&TestRandom>().Tcp().TransmitBufferSize(590U).TcpMinimumRetransmitMs(60000U).TcpGiveUpMs(TcpIp::MaximumTcpIntervalMs);
static_assert(mostConnections.Check() && mostConnections.GetSettings().tcpConnections == 32U);
static_assert(largestRings.Check() && largestRings.GetSettings().tcpSendBytes == 65535U && largestRings.GetSettings().tcpReceiveBytes == 65535U);
static_assert(shortestTimes.Check() && shortestTimes.GetSettings().tcpMinimumRetransmitMs == 200U);
static_assert(shortestTimes.GetSettings().tcpMaximumSegmentLifetimeMs == 1U && shortestTimes.GetSettings().tcpGiveUpMs == 1000U);
static_assert(longestTimes.Check() && longestTimes.GetSettings().tcpMinimumRetransmitMs == 60000U);
static_assert(longestTimes.GetSettings().tcpGiveUpMs == TcpIp::MaximumTcpIntervalMs);


static void BuilderAcceptsItsOwnLimits() {
	VHAL_CHECK(mostConnections.Check());
	VHAL_CHECK(largestRings.Check());
	VHAL_CHECK(shortestTimes.Check());
	VHAL_CHECK(longestTimes.Check());
	VHAL_CHECK_EQ(mostConnections.GetSettings().tcpSendBytes, 536U);
	VHAL_CHECK_EQ(largestRings.GetSettings().tcpReceiveBytes, 65535U);
	VHAL_CHECK_EQ(shortestTimes.GetSettings().tcpMaximumSegmentLifetimeMs, 1U);
	VHAL_CHECK_EQ(longestTimes.GetSettings().tcpGiveUpMs, 0x7FFFFFFFU);
}


// The table of an interface with TcpListeners(): the slots of a listener keep their owner and their place in the order of AcceptTcp.
// The listener's table with the same 64-byte rings: ClaimForListener takes the listener's owner and the peer's MAC address, and the table's sizes.
struct ListenerTable : public TcpConnectionTable<4U, 64U, 64U, &TestRandom, 0U, true> {
	std::size_t ClaimForListener(uint16 localPort, Endpoint remote, uint8 listener, uint16 listenerGeneration, const MacAddress& peerMac) {
		return TcpConnectionTable<4U, 64U, 64U, &TestRandom, 0U, true>::ClaimForListener(localPort, remote, listener, listenerGeneration, peerMac, 64U, 64U);
	}
};


// Claims a slot for the listener and passive-opens it from a SYN of remote, as the interface does. The initial sequence number is 1000. The
// connection waits in SYN-RECEIVED, and it has no place in the order of AcceptTcp yet.
static std::size_t OpenWaiting(ListenerTable& table, Endpoint remote) {
	MacAddress peerMac;
	std::size_t index = table.ClaimForListener(80U, remote, 0U, 1U, peerMac);
	VHAL_CHECK(index != ListenerTable::noConnection);
	Peer peer;
	TcpSegment syn = peer.Segment(TcpSegment::flagSyn, 5000U, 0U, "", 8192U, 1460U);
	TcpConnection& connection = table.slots[index].connection;
	connection.OpenPassive(Endpoint{ localAddress, 80U }, remote, 1000U, syn, 1460U, TcpSocketSettings(), TcpConnection::TcpLimits(), 0U);
	VHAL_CHECK(connection.State() == TcpState::synReceived);
	TcpConnection::TcpOutgoing synAck;
	VHAL_CHECK(connection.NextSegment(0U, synAck));
	connection.Sent(synAck, 0U);
	return index;
}


// Completes the handshake of a waiting slot with its ACK, and gives it its place in the order of AcceptTcp.
static void CompleteHandshake(ListenerTable& table, std::size_t index) {
	Peer peer;
	TcpSegment reset;
	TcpConnection& connection = table.slots[index].connection;
	VHAL_CHECK(!connection.Arrive(peer.Segment(TcpSegment::flagAcknowledge, 5001U, 1001U), 0U, reset));
	VHAL_CHECK(connection.State() == TcpState::established);
	table.NoteEstablished(index);
}


// Three connections of one listener are waiting, and their handshakes complete in the order of the slots 2, 0 and 1. AcceptTcp gives them in
// the order of establishing, and not the order of the slots: FindAccepted gives the first one that was established, the next one after its
// accept, and so on. A connection of another generation of the listener is not given. The counter that orders them is 32 bits and compares
// with TcpSequence::Before, so the order holds across its wrap; the wrap itself is not reached in this test, since the counter starts at 0.
static void AcceptOrderIsTheOrderOfEstablishing() {
	ListenerTable table;
	std::array<Endpoint, 3U> remotes{ remoteOne, remoteTwo, Endpoint{ Ipv4Address(10, 200, 0, 4), 5001U } };
	std::array<std::size_t, 3U> indexes{};
	for (std::size_t position = 0U; position < 3U; position++) {
		indexes[position] = OpenWaiting(table, remotes[position]);
	}

	VHAL_CHECK_EQ(table.WaitingCount(0U, 1U), 3U);
	VHAL_CHECK_EQ(table.FindAccepted(0U, 1U), ListenerTable::noConnection);
	CompleteHandshake(table, indexes[2U]);
	CompleteHandshake(table, indexes[0U]);
	CompleteHandshake(table, indexes[1U]);
	VHAL_CHECK_EQ(table.FindAccepted(0U, 2U), ListenerTable::noConnection);

	std::array<std::size_t, 3U> given{};
	for (std::size_t position = 0U; position < 3U; position++) {
		given[position] = table.FindAccepted(0U, 1U);
		VHAL_CHECK(given[position] != ListenerTable::noConnection);
		TcpSocket handle = table.Accept(given[position]);
		VHAL_CHECK(table.Resolve(handle) != nullptr);
	}

	VHAL_CHECK_EQ(given[0U], indexes[2U]);
	VHAL_CHECK_EQ(given[1U], indexes[0U]);
	VHAL_CHECK_EQ(given[2U], indexes[1U]);
	VHAL_CHECK_EQ(table.FindAccepted(0U, 1U), ListenerTable::noConnection);
	VHAL_CHECK_EQ(table.WaitingCount(0U, 1U), 0U);
}


// A connection that is established gets its place once: a later arrival does not move it behind the ones established after it.
static void NoteEstablishedKeepsTheFirstPlace() {
	ListenerTable table;
	std::size_t first = OpenWaiting(table, remoteOne);
	std::size_t second = OpenWaiting(table, remoteTwo);
	CompleteHandshake(table, first);
	CompleteHandshake(table, second);
	table.NoteEstablished(first);
	VHAL_CHECK_EQ(table.FindAccepted(0U, 1U), first);
}


// A waiting slot that is established is not half open, so its segments take the ordinary route, which asks ARP (HalfOpenPeerMac).
static void EstablishedWaitingSlotIsNotHalfOpen() {
	ListenerTable table;
	std::size_t index = OpenWaiting(table, remoteOne);
	MacAddress halfOpenMac;
	VHAL_CHECK(table.HalfOpenPeerMac(index, halfOpenMac));
	CompleteHandshake(table, index);
	VHAL_CHECK(!table.HalfOpenPeerMac(index, halfOpenMac));
}


// A slot that an active open claims loses the owner of the listener that freed it, so no half-open answer goes to the old peer's MAC address
// (Claim gives a slot no listener). The owner is set, and the slot is free until its connection opens.
static void ClaimedSlotHasNoListenerOwner() {
	ListenerTable table;
	MacAddress peerMac;
	std::size_t index = table.ClaimForListener(80U, remoteOne, 0U, 1U, peerMac);
	VHAL_CHECK(index != ListenerTable::noConnection);
	Result<TcpSocket> claimed = table.Claim(81U, remoteTwo, 64U, 64U);
	VHAL_CHECK(claimed.IsOk());
	VHAL_CHECK_EQ(static_cast<std::size_t>(claimed.Value().index), index);

	Peer peer;
	TcpSegment reset;
	TcpConnection& connection = table.slots[index].connection;
	connection.OpenActive(Endpoint{ localAddress, 81U }, remoteTwo, 1000U, 1460U, TcpSocketSettings(), TcpConnection::TcpLimits(), 0U);
	VHAL_CHECK(!connection.Arrive(peer.Segment(TcpSegment::flagSyn, 5000U, 0U, "", 8192U, 1460U), 0U, reset));
	VHAL_CHECK(connection.State() == TcpState::synReceived);
	MacAddress halfOpenMac;
	VHAL_CHECK(!table.HalfOpenPeerMac(index, halfOpenMac));
}


// Claim gives busy when every slot is busy (TcpConnectionTable::Claim): the fifth claim of a table of four slots is refused with busy.
static void ClaimOfAFullTableIsBusy() {
	ListenerTable table;
	for (uint16 port = 60000U; port < 60004U; port++) {
		VHAL_CHECK(table.Claim(port, remoteOne, 64U, 64U).IsOk());
	}

	Result<TcpSocket> refused = table.Claim(60004U, remoteOne, 64U, 64U);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK(refused.Error() == ResultStatus::busy);
}


// An allocator that counts the blocks it gives and takes back. The blocks come from a pool of the test, so nothing is freed for real.
class CountingAllocator : public Memory::IPinnedAllocator {
public:
	std::size_t given = 0U;
	std::size_t released = 0U;

	void* AllocatePinned(std::size_t size, std::size_t alignment) override {
		static_cast<void>(alignment);
		if (used + size > pool.size()) {
			return nullptr;
		}

		void* block = pool.data() + used;
		used += size;
		given++;
		return block;
	}

	void ReleasePinned(void* data) override {
		if (data != nullptr) {
			released++;
		}
	}

private:
	std::array<uint8, 4096U> pool{};
	std::size_t used = 0U;
};


using PinnedTable = TcpConnectionTable<2U, 64U, 64U, &TestRandom, 0U, false, 0U, true>;


// A free slot that still holds its blocks gives them back before a claim takes new ones (TcpConnectionTable::AttachPinned). The release of the
// handle frees the slot without a sweep, so the next claim of the same slot returns the two blocks of the first claim.
static void ClaimReturnsTheBlocksOfAFreeSlot() {
	CountingAllocator allocator;
	PinnedTable table;
	table.SetAllocator(allocator);
	Result<TcpSocket> first = table.Claim(60000U, remoteOne, 64U, 64U);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(table.Release(first.Value()));
	VHAL_CHECK_EQ(allocator.released, 0U);

	VHAL_CHECK(table.Claim(60001U, remoteOne, 64U, 64U).IsOk());
	VHAL_CHECK_EQ(allocator.released, 2U);
	VHAL_CHECK_EQ(allocator.given, 4U);
}


// A table with blocks and no allocator refuses a claim with outOfMemory (AttachPinned), so no block is asked from nothing.
static void ClaimWithoutAnAllocatorIsOutOfMemory() {
	PinnedTable table;
	Result<TcpSocket> refused = table.Claim(60000U, remoteOne, 64U, 64U);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK(refused.Error() == ResultStatus::outOfMemory);
}


// The TIME-WAIT entries of the table (TcpTimeWaitTable): an entry given unused is stored as used, an entry with the key of a stored one replaces
// it, and a removed entry holds no port. The port of an entry is in use for PortUsed, which the choice of a listener's port asks.
static void TimeWaitEntriesHoldTheirKeyAndPort() {
	using TimeWaitTable = TcpConnectionTable<2U, 64U, 64U, &TestRandom, 0U, false, 4U>;
	TimeWaitTable table;
	TcpIp::TcpTimeWaitEntry entry;
	entry.remote = remoteOne;
	entry.localPort = 50100U;
	entry.sendNext = 10U;
	entry.used = false;
	table.timeWait.Insert(entry, 0U);
	VHAL_CHECK(table.timeWait.KeyUsed(remoteOne, 50100U));
	VHAL_CHECK(table.PortUsed(50100U));

	entry.sendNext = 77U;
	entry.used = true;
	table.timeWait.Insert(entry, 0U);
	std::size_t used = 0U;
	std::size_t usedIndex = 0U;
	for (std::size_t index = 0U; index < 4U; index++) {
		if (table.timeWait.entries[index].used) {
			used++;
			usedIndex = index;
		}
	}

	VHAL_CHECK_EQ(used, 1U);
	VHAL_CHECK_EQ(table.timeWait.entries[usedIndex].sendNext, 77U);
	table.timeWait.Remove(usedIndex);
	VHAL_CHECK(!table.PortUsed(50100U));
}


// Close of a listener handle (TcpListenerTable::Close): a live handle closes and returns true, and a stale one returns false and changes nothing,
// so the entry that now holds the port stays open.
static void ListenerCloseRefusesStaleHandles() {
	TcpIp::TcpListenerTable<2U> listeners;
	TcpIp::TcpListenerSettings settings;
	TcpIp::TcpListener first = listeners.Open(0U, 80U, settings);
	VHAL_CHECK(listeners.Close(first));
	TcpIp::TcpListener second = listeners.Open(0U, 81U, settings);
	VHAL_CHECK(!listeners.Close(first));
	VHAL_CHECK(listeners.Resolve(second) != nullptr);
	VHAL_CHECK(listeners.Close(second));
}


// Resolve refuses an index equal to the count of the table (TcpListenerTable::Resolve). The entry that follows the table in the holder is open
// with the handle's generation, so a read past the table would find it.
struct ListenerHolder {
	TcpIp::TcpListenerTable<2U> table;
	TcpIp::TcpListenerTable<2U>::Entry after;
};


static void ListenerResolveRefusesTheCount() {
	ListenerHolder holder;
	holder.after.localPort = 82U;
	holder.after.open = true;
	holder.after.generation = 5U;
	TcpIp::TcpListener beyond;
	beyond.index = 2U;
	beyond.generation = 5U;
	VHAL_CHECK(holder.table.Resolve(beyond) == nullptr);
}


int main() {
	NoteEstablishedKeepsTheFirstPlace();
	EstablishedWaitingSlotIsNotHalfOpen();
	ClaimedSlotHasNoListenerOwner();
	ClaimOfAFullTableIsBusy();
	ClaimReturnsTheBlocksOfAFreeSlot();
	ClaimWithoutAnAllocatorIsOutOfMemory();
	TimeWaitEntriesHoldTheirKeyAndPort();
	ListenerCloseRefusesStaleHandles();
	ListenerResolveRefusesTheCount();
	AcceptOrderIsTheOrderOfEstablishing();
	FirstPortIsChosenAfterTheSecretIsDrawn();
	SecretIsDrawnOnlyOnce();
	ConsecutivePortsForOneRemoteEnd();
	PortInUseWithTheSameRemoteEndIsSkipped();
	PortInUseWithAnotherRemoteEndIsNotSkipped();
	SeveralUsedPortsAreAllSkipped();
	PortInUseNeedsTheSameRemoteEnd();
	EveryEphemeralPortButOneInUse();
	InitialSequenceIsTimerPlusKeyedHash();
	InitialSequenceAdvancesWithTheTimer();
	InitialSequenceDependsOnTheEnds();
	InitialSequenceTimerWraps();
	ClaimGivesTheFirstFreeSlot();
	ReleasedUnopenedSlotIsReused();
	FailedConnectionKeepsItsSlot();
	OpenedConnectionIsFreeOnceReleased();
	ResetWaitsInTheSlotUntilItIsSent();
	FindConnectionNeedsTheEndsAndAUsedSlot();
	GenerationWrapsPast65535WithoutZero();
	QuotedSequenceIsInFlightOnly();
	BuilderKeepsTheTcpSettings();
	SettingsAndCountersOfTheSocketModule();
	FreeSlotDoesNotHoldItsPort();
	BuilderAcceptsItsOwnLimits();
	return VhalCheck::Finish("TestTcpConnectionTable");
}
