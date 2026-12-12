// The MQTT broker core of MQTT 3.1.1 over FakeListener and a fake clock. The clock is a global millisecond counter that the fake listener and
// the fake transports advance when they wait, so a Poll ends on the fake clock. Most brokers here use an idle wait of 1 ms, so the clock moves
// in steps that a test can time exactly. The cases: the accept limit, the CONNACK bytes, protocol level 3, the empty and the long identifiers
// (with the assigned identifiers unique), a chosen identifier in the assigned "auto-" namespace that is refused, the duplicate identifier that takes over, a first packet that is not CONNECT, a second CONNECT, the
// connect timeout, the keep-alive at 1.5 times its Keep Alive and not before, a PINGREQ that resets it, a Keep Alive of 0, PINGREQ and
// PINGRESP, DISCONNECT, a peer close, a malformed and an oversize packet, a freed slot that is reused, Poll(0), the idle wait as the
// timeout of Accept and of Read, the clock wrapping during a keep-alive, the statistics, Close(), and a write and a read error.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>


static uint32 fakeNowMs = 0U;


static uint32 FakeNowMs() {
	return fakeNowMs;
}


// The listener of every broker here: four connections, which the test offers one at a time.
using Scripted = FakeListener<4U>;


// Four clients at most, and an idle wait of 1 ms, so a wait moves the clock by 1 ms.
using TimedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<Scripted>().Clock<&FakeNowMs>().IdleWait(1U);
}>;


// One client at most, for the slot reuse.
using SingleBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<Scripted>().Clock<&FakeNowMs>().MaxClients(1U).IdleWait(1U);
}>;


// Two clients at most, for the limit and for the takeover.
using PairBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<Scripted>().Clock<&FakeNowMs>().MaxClients(2U).IdleWait(1U);
}>;


// Three clients at most, for the unique assigned identifiers.
using TrioBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<Scripted>().Clock<&FakeNowMs>().MaxClients(3U).IdleWait(1U);
}>;


// A connect timeout of 100 ms.
using ConnectTimeoutBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<Scripted>().Clock<&FakeNowMs>().ConnectTimeout(100U).IdleWait(1U);
}>;


// A receive buffer of 32 bytes, so a packet over that is refused on receive.
using SmallPacketBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<Scripted>().Clock<&FakeNowMs>().MaxPacketSize(32U).IdleWait(1U);
}>;


// The default settings: four clients, 256 bytes, and an idle wait of 10 ms.
using DefaultBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<Scripted>().Clock<&FakeNowMs>();
}>;


// Every transport of the listener, and the listener itself, read the fake clock.
static void AttachClock(Scripted& listener) {
	listener.clockMs = &fakeNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &fakeNowMs;
	}
}


static std::vector<uint8> Bytes(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


static std::vector<uint8> Concat(const std::vector<uint8>& first, const std::vector<uint8>& second) {
	std::vector<uint8> joined = first;
	joined.insert(joined.end(), second.begin(), second.end());
	return joined;
}


static bool SameBytes(std::span<const uint8> actual, std::span<const uint8> expected) {
	return std::equal(actual.begin(), actual.end(), expected.begin(), expected.end());
}


// A CONNECT with the identifier, the connect flags (0x02 is Clean Session 1), the Keep Alive and the protocol level given (MQTT 3.1.1
// section 3.1). The identifier is written with its two-byte length.
static std::vector<uint8> ConnectBytes(std::string_view identifier, uint8 connectFlags, uint16 keepAliveSeconds, uint8 level = 4U) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', level, connectFlags, static_cast<uint8>(keepAliveSeconds >> 8U),
		static_cast<uint8>(keepAliveSeconds & 0xFFU), 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// The CONNECT of Clean Session 1 with a Keep Alive of 60, for the identifier given.
static std::vector<uint8> Connect(std::string_view identifier) {
	return ConnectBytes(identifier, 0x02U, 60U);
}


// A CONNACK with Session Present 0 and the return code given (MQTT 3.1.1 section 3.2).
static std::vector<uint8> Connack(uint8 code) {
	return Bytes({ 0x20U, 0x02U, 0x00U, code });
}


static std::vector<uint8> PingRequest() {
	return Bytes({ 0xC0U, 0x00U });
}


static std::vector<uint8> PingResponse() {
	return Bytes({ 0xD0U, 0x00U });
}


static std::vector<uint8> Disconnect() {
	return Bytes({ 0xE0U, 0x00U });
}


// A connection that the test queues bytes on: the bytes of Connect(identifier), then of the others.
static void QueueConnect(Scripted& listener, std::size_t index, std::string_view identifier) {
	listener.Offer();
	listener.connections[index].Queue(Connect(identifier));
}


// The Client Identifier of the last message that the handler saw.
static std::string lastRecordedIdentifier;


static void RecordIdentifier(const TimedBroker::Message& message) {
	lastRecordedIdentifier = std::string(message.clientIdentifier);
}


// The limit: with two clients and three connections offered, the third is never accepted, and Accept is not called again once both slots are
// taken. The accepts stay at two, however long the broker runs.
static void TestAcceptsUpToMaxClientsThenStopsAccepting() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.Offer();
	listener.Offer();
	PairBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(100U), ResultStatus::ok);
	VHAL_CHECK_EQ(listener.acceptedCount, 2U);
	VHAL_CHECK_EQ(listener.acceptTimeouts.size(), 2U);

	VHAL_CHECK_EQ(broker.Poll(100U), ResultStatus::ok);
	VHAL_CHECK_EQ(listener.acceptedCount, 2U);
	VHAL_CHECK_EQ(listener.acceptTimeouts.size(), 2U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
}


// A CONNECT with Clean Session 1 is answered with CONNACK 0x00 and Session Present 0, and the client is counted.
static void TestConnackZeroForAcceptedConnect() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "abc");
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Connack(0U)));
	VHAL_CHECK(listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);
}


// A protocol level other than 4 gets CONNACK 0x01, then the connection is closed (MQTT-3.1.2-2). It is counted as refused.
static void TestProtocolLevelThreeIsAnsweredWithCodeOneAndClosed() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(ConnectBytes("abc", 0x02U, 60U, 3U));
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Bytes({ 0x20U, 0x02U, 0x00U, 0x01U })));
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 0U);
}


// An empty Client Identifier with Clean Session 0 gets CONNACK 0x02, then the connection is closed (MQTT-3.1.3-8).
static void TestEmptyIdentifierWithCleanSessionZeroIsRefused() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(ConnectBytes("", 0x00U, 60U));
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Connack(0x02U)));
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);
}


// Empty identifiers with Clean Session 1 are given unique identifiers (MQTT-3.1.3-6, MQTT-3.1.3-7). Three of them stay three clients: had
// two got the same identifier, the second would have taken the place of the first, and the count would be lower.
static void TestEmptyIdentifierWithCleanSessionOneGetsUniqueIdentifiers() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	for (std::size_t index = 0U; index < 3U; index++) {
		listener.Offer();
		listener.connections[index].Queue(ConnectBytes("", 0x02U, 60U));
	}

	TrioBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.GetClientCount(), 3U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 3U);
	for (std::size_t index = 0U; index < 3U; index++) {
		VHAL_CHECK(SameBytes(listener.connections[index].written, Connack(0x00U)));
		VHAL_CHECK(listener.connections[index].IsOpen());
	}
}


// An identifier of 23 bytes is the longest that the default allows, and it is accepted. One of 24 bytes gets CONNACK 0x02 and is closed
// (MQTT-3.1.3-9).
static void TestIdentifierLongerThanMaximumIsRefusedAndMaximumIsAccepted() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "abcdefghijklmnopqrstuvw");
	QueueConnect(listener, 1U, "abcdefghijklmnopqrstuvwx");
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(listener.connections[0].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[1].written, Connack(0x02U)));
	VHAL_CHECK(!listener.connections[1].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);
}


// The text "auto-" is the broker's namespace. A client that chooses an identifier that begins with it gets CONNACK 0x02 and is closed (section
// 3.1.3.1), and it takes over nothing. The refused client does not use the counter, so an empty identifier after it is still assigned "auto-1".
// A chosen "auto-1" that comes while that assigned client is connected is refused too, and the assigned client keeps its connection.
static void TestClientChosenIdentifierInTheAssignedNamespaceIsRefused() {
	fakeNowMs = 0U;
	lastRecordedIdentifier.clear();
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "auto-1");
	QueueConnect(listener, 1U, "");
	QueueConnect(listener, 2U, "auto-1");
	TimedBroker broker(listener);
	broker.SetMessageHandler(&RecordIdentifier);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Connack(0x02U)));
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[1].written, Connack(0x00U)));
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[2].written, Connack(0x02U)));
	VHAL_CHECK(!listener.connections[2].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);

	listener.connections[1].Queue(Bytes({ 0x30U, 0x03U, 0x00U, 0x01U, 'x' }));
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK_EQ(lastRecordedIdentifier, std::string("auto-1"));
}


// A second client with the identifier of a connected client takes its place (MQTT-3.1.4-2). The old connection is closed, and the new one is
// accepted with CONNACK 0x00.
static void TestDuplicateIdentifierTakesOver() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "abc");
	QueueConnect(listener, 1U, "abc");
	PairBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(listener.connections[0].closeCount, 1);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Connack(0x00U)));
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[1].written, Connack(0x00U)));
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 0U);
}


// The first packet of a connection must be CONNECT (MQTT-3.1.0-1). A PINGREQ first closes it with no CONNACK, and the close is a protocol
// error.
static void TestFirstPacketNotConnectClosesWithoutConnack() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(PingRequest());
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(listener.connections[0].written.empty());
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A second CONNECT on a connected client is a protocol violation, and the connection is closed (MQTT-3.1.0-2). Only the first CONNACK was sent.
static void TestSecondConnectClosesTheConnection() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(Connect("abc"));
	listener.connections[0].Queue(Connect("abc"));
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Connack(0x00U)));
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A connection that sends nothing is closed when its ConnectTimeout (100 ms) has passed (MQTT 3.1.4, step 1). Not before.
static void TestConnectTimeoutClosesSilentConnection() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	ConnectTimeoutBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(99U), ResultStatus::ok);
	VHAL_CHECK(listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTimeout, 0U);

	VHAL_CHECK_EQ(broker.Poll(1U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 100U);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(listener.connections[0].written.empty());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTimeout, 1U);
}


// The keep-alive with a Keep Alive of 2 seconds: the connection is still open at 2999 ms after its last packet, and closed at exactly 3000 ms
// (MQTT-3.1.2-24, one and a half times the Keep Alive).
static void TestKeepAliveClosesExactlyAtOneAndAHalfTimesK() {
	fakeNowMs = 5000U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(ConnectBytes("abc", 0x02U, 2U));
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(2999U), ResultStatus::ok);
	VHAL_CHECK(listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTimeout, 0U);

	VHAL_CHECK_EQ(broker.Poll(1U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 8000U);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTimeout, 1U);
}


// A PINGREQ is a Control Packet, so it restarts the keep-alive. With a Keep Alive of 1 second, a PINGREQ at 1000 ms moves the close from 1500 ms
// to 2500 ms.
static void TestPingreqRestartsTheKeepAlive() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(ConnectBytes("abc", 0x02U, 1U));
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(1000U), ResultStatus::ok);
	listener.connections[0].Queue(PingRequest());
	VHAL_CHECK_EQ(broker.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 1000U);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Concat(Connack(0x00U), PingResponse())));

	VHAL_CHECK_EQ(broker.Poll(1499U), ResultStatus::ok);
	VHAL_CHECK(listener.connections[0].IsOpen());

	VHAL_CHECK_EQ(broker.Poll(1U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 2500U);
	VHAL_CHECK(!listener.connections[0].IsOpen());
}


// A Keep Alive of 0 turns the keep-alive off: a silent client is not closed for inactivity, however long the broker waits. The default broker
// is used here, with its 10 ms idle wait, so the run stays short.
static void TestKeepAliveZeroNeverClosesForInactivity() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(ConnectBytes("abc", 0x02U, 0U));
	DefaultBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(100000U), ResultStatus::ok);
	VHAL_CHECK(listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTimeout, 0U);
}


// A PINGREQ is answered with a PINGRESP, the two bytes of MQTT 3.1.1 section 3.13 (MQTT 3.12.4).
static void TestPingreqIsAnsweredWithPingresp() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(Concat(Connect("abc"), PingRequest()));
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Concat(Connack(0x00U), PingResponse())));
	VHAL_CHECK(listener.connections[0].IsOpen());
}


// A DISCONNECT closes the connection, and the broker sends nothing for it (section 3.14.4). The close is not an error, so no count changes.
static void TestDisconnectClosesWithNothingSent() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(Connect("abc"));
	TimedBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);

	listener.connections[0].Queue(Disconnect());
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[0].written, Connack(0x00U)));
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);

	TimedBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.accepted, 1U);
	VHAL_CHECK_EQ(statistics.refused, 0U);
	VHAL_CHECK_EQ(statistics.closedByProtocolError, 0U);
	VHAL_CHECK_EQ(statistics.closedByPeer, 0U);
}


// The peer closes one of two connections. Only that client goes: the other one stays, and it still gets its PINGRESP.
static void TestPeerCloseClosesOnlyThatClient() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "a");
	QueueConnect(listener, 1U, "b");
	TimedBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);

	listener.connections[0].CloseFromPeer();
	listener.connections[1].Queue(PingRequest());
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[1].written, Concat(Connack(0x00U), PingResponse())));
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByPeer, 1U);
}


// A malformed packet (a PINGREQ whose flags are not 0) closes its client only. The other client stays.
static void TestMalformedPacketClosesOnlyThatClient() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "a");
	QueueConnect(listener, 1U, "b");
	TimedBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);

	listener.connections[0].Queue(Bytes({ 0xC1U, 0x00U }));
	listener.connections[1].Queue(PingRequest());
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[1].written, Concat(Connack(0x00U), PingResponse())));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A packet larger than MaxPacketSize (32 bytes here) is refused on receive, and only its client is closed. The header alone shows the size.
static void TestOversizePacketClosesOnlyThatClient() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "a");
	QueueConnect(listener, 1U, "b");
	SmallPacketBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);

	listener.connections[0].Queue(Bytes({ 0x30U, 0x40U }));
	listener.connections[1].Queue(PingRequest());
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[1].written, Concat(Connack(0x00U), PingResponse())));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A slot that is freed is taken by the next connection. With one slot: the first client disconnects, and the second one is accepted into it.
static void TestFreedSlotIsReused() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(Concat(Connect("a"), Disconnect()));
	SingleBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);

	QueueConnect(listener, 1U, "b");
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK_EQ(listener.acceptedCount, 2U);
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 2U);
}


// Poll(0) makes exactly one pass and does not wait. The one pass accepts the connection, reads once from it with timeout 0, and returns. No
// time passes.
static void TestPollZeroMakesOnePass() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "abc");
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(listener.acceptTimeouts == std::vector<uint32>({ 0U }));
	VHAL_CHECK(listener.connections[0].readTimeouts == std::vector<uint32>({ 0U }));
	VHAL_CHECK_EQ(fakeNowMs, 0U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
}


// An idle broker with no connection waits in its Accept: the wait is min(time left, IdleWait), so with 10 ms of idle wait and 35 ms of Poll
// the timeouts are 0 (the first pass, not idle yet), 10, 10, 10 and the 5 ms that are left.
static void TestIdleWaitReachesAcceptAsTheTimeout() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	DefaultBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(35U), ResultStatus::ok);
	VHAL_CHECK(listener.acceptTimeouts == std::vector<uint32>({ 0U, 10U, 10U, 10U, 5U }));
	VHAL_CHECK_EQ(fakeNowMs, 35U);
}


// With every slot taken, Accept is not called, and the idle wait goes to the first Receive. Four connections are open and silent. The first
// slot is read with timeout 0 while the passes handle something, then with the idle wait, min(time left, 10), until the Poll ends.
static void TestIdleWaitReachesReadAsTheTimeout() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	for (std::size_t index = 0U; index < 4U; index++) {
		listener.Offer();
	}

	DefaultBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(35U), ResultStatus::ok);
	VHAL_CHECK_EQ(listener.acceptedCount, 4U);
	VHAL_CHECK(listener.connections[0].readTimeouts == std::vector<uint32>({ 0U, 0U, 0U, 0U, 0U, 10U, 10U, 10U, 5U }));
	VHAL_CHECK_EQ(fakeNowMs, 35U);
}


// The clock wraps past 2^32 during a keep-alive. The CONNECT is accepted 2048 ms before the wrap, with a Keep Alive of 2 seconds. The
// connection is still open at 2999 ms after it, and closed at 3000 ms, which is on the far side of the wrap.
static void TestClockWrapsDuringKeepAlive() {
	fakeNowMs = 0xFFFFF800U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(ConnectBytes("abc", 0x02U, 2U));
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(2999U), ResultStatus::ok);
	VHAL_CHECK(listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(fakeNowMs, 0x3B7U);

	VHAL_CHECK_EQ(broker.Poll(1U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 0x3B8U);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTimeout, 1U);
}


// Each outcome is counted once. Four connections: one refused for its protocol level, one whose first packet is a PINGREQ, one refused for an
// empty identifier with Clean Session 0, and one accepted and then closed by the peer.
static void TestStatisticsCountEachOutcome() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	listener.Offer();
	listener.connections[0].Queue(ConnectBytes("abc", 0x02U, 60U, 3U));
	listener.Offer();
	listener.connections[1].Queue(PingRequest());
	listener.Offer();
	listener.connections[2].Queue(ConnectBytes("", 0x00U, 60U));
	listener.Offer();
	listener.connections[3].Queue(Connect("x"));
	listener.connections[3].CloseFromPeer();
	TimedBroker broker(listener);

	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	TimedBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.accepted, 1U);
	VHAL_CHECK_EQ(statistics.refused, 2U);
	VHAL_CHECK_EQ(statistics.closedByProtocolError, 1U);
	VHAL_CHECK_EQ(statistics.closedByTimeout, 0U);
	VHAL_CHECK_EQ(statistics.closedByPeer, 1U);
	VHAL_CHECK_EQ(statistics.closedByTransportError, 0U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
}


// Close() closes every connection and the listener, and no client is left. A Poll after it reports the closed listener.
static void TestCloseClosesEveryConnectionAndTheListener() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "a");
	QueueConnect(listener, 1U, "b");
	TimedBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.GetClientCount(), 2U);

	broker.Close();
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(!listener.connections[1].IsOpen());
	VHAL_CHECK_EQ(listener.closeCount, 1);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 2U);
	VHAL_CHECK_EQ(broker.Poll(0U), ResultStatus::noConnection);
}


// A write error closes that client only: its PINGRESP cannot be sent. The other client stays.
static void TestWriteErrorClosesOnlyThatClient() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "a");
	QueueConnect(listener, 1U, "b");
	TimedBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);

	listener.connections[0].FailWrite(ResultStatus::writeError);
	listener.connections[0].Queue(PingRequest());
	listener.connections[1].Queue(PingRequest());
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[1].written, Concat(Connack(0x00U), PingResponse())));
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTransportError, 1U);
}


// A read error closes that client only, and it is counted as a transport error. The other client stays.
static void TestReadErrorClosesOnlyThatClient() {
	fakeNowMs = 0U;
	Scripted listener;
	AttachClock(listener);
	QueueConnect(listener, 0U, "a");
	QueueConnect(listener, 1U, "b");
	TimedBroker broker(listener);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);

	listener.connections[0].FailRead(ResultStatus::readError);
	VHAL_CHECK_EQ(broker.Poll(10U), ResultStatus::ok);
	VHAL_CHECK(!listener.connections[0].IsOpen());
	VHAL_CHECK(listener.connections[1].IsOpen());
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTransportError, 1U);
}


int main() {
	TestAcceptsUpToMaxClientsThenStopsAccepting();
	TestConnackZeroForAcceptedConnect();
	TestProtocolLevelThreeIsAnsweredWithCodeOneAndClosed();
	TestEmptyIdentifierWithCleanSessionZeroIsRefused();
	TestEmptyIdentifierWithCleanSessionOneGetsUniqueIdentifiers();
	TestClientChosenIdentifierInTheAssignedNamespaceIsRefused();
	TestIdentifierLongerThanMaximumIsRefusedAndMaximumIsAccepted();
	TestDuplicateIdentifierTakesOver();
	TestFirstPacketNotConnectClosesWithoutConnack();
	TestSecondConnectClosesTheConnection();
	TestConnectTimeoutClosesSilentConnection();
	TestKeepAliveClosesExactlyAtOneAndAHalfTimesK();
	TestPingreqRestartsTheKeepAlive();
	TestKeepAliveZeroNeverClosesForInactivity();
	TestPingreqIsAnsweredWithPingresp();
	TestDisconnectClosesWithNothingSent();
	TestPeerCloseClosesOnlyThatClient();
	TestMalformedPacketClosesOnlyThatClient();
	TestOversizePacketClosesOnlyThatClient();
	TestFreedSlotIsReused();
	TestPollZeroMakesOnePass();
	TestIdleWaitReachesAcceptAsTheTimeout();
	TestIdleWaitReachesReadAsTheTimeout();
	TestClockWrapsDuringKeepAlive();
	TestStatisticsCountEachOutcome();
	TestCloseClosesEveryConnectionAndTheListener();
	TestWriteErrorClosesOnlyThatClient();
	TestReadErrorClosesOnlyThatClient();
	return VhalCheck::Finish("TestBroker");
}
