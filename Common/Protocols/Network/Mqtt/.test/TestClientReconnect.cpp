// The reconnect module of the client over FakeTransport and the simulated system clock (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 3.8 and 4.4).
// The backoff: the first attempt initialDelayMs after a loss and no sooner, each failed attempt doubling the delay up to the maximum, and a success
// that resets it. What stops or restarts it: Disconnect, and a Connect by the caller that resets the backoff. The resubscribe after a server with no
// session: one SUBSCRIBE per slot at its quality, the SUBACK awaited, and a 0x80 that frees the slot; and nothing when the session is present. The
// connection handler: the order of its events, and a handler that publishes. The edges: a Poll that waits no longer than the next attempt, the clock
// that wraps past 2^32 during the wait, and a QoS 1 entry that a store keeps and the reconnect resends. The size: the module off costs nothing, and the
// kept options cost their bytes.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/MemorySessionStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalSystem.h>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// The clock that the client reads: the low 32 bits of the simulated system clock. A delay of the client moves it (FakeTransport with
// advancesSystemClock, and the reconnect wait), and a test moves it with VhalSim::SetMs.
static uint32 SimulatedNowMs() {
	return static_cast<uint32>(VhalSim::clockMs);
}


static uint8 HighByte(uint16 value) {
	return static_cast<uint8>(value >> 8U);
}


static uint8 LowByte(uint16 value) {
	return static_cast<uint8>(value & 0xFFU);
}


static std::vector<uint8> Bytes(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


// The bytes of several parts, one after the other.
static std::vector<uint8> Join(std::initializer_list<std::vector<uint8>> parts) {
	std::vector<uint8> joined;
	for (const std::vector<uint8>& part : parts) {
		joined.insert(joined.end(), part.begin(), part.end());
	}

	return joined;
}


// The bytes that a transport holds after the given position, for a test that checks the writes of one call.
static std::vector<uint8> WrittenSince(const FakeTransport& transport, std::size_t position) {
	return std::vector<uint8>(transport.written.begin() + static_cast<std::ptrdiff_t>(position), transport.written.end());
}


static std::span<const uint8> SpanOf(const std::vector<uint8>& bytes) {
	return std::span<const uint8>(bytes.data(), bytes.size());
}


// A CONNACK that accepts the connection, with Session Present 0 (MQTT 3.1.1 section 3.2).
static std::vector<uint8> ConnackOk() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// A CONNACK that accepts the connection with Session Present 1: the server has the session.
static std::vector<uint8> ConnackSessionPresent() {
	return Bytes({ 0x20U, 0x02U, 0x01U, 0x00U });
}


// The CONNECT of the tests: the Client Identifier "c", a Keep Alive of 60 seconds, and the Clean Session flag given (MQTT 3.1.1 section 3.1).
static std::vector<uint8> ConnectBytes(bool cleanSession) {
	return Bytes({ 0x10U, 0x0DU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, static_cast<uint8>(cleanSession ? 0x02U : 0x00U), 0x00U, 0x3CU, 0x00U,
		0x01U, 'c' });
}


// A SUBSCRIBE with one filter at the quality given (MQTT 3.1.1 section 3.8).
static std::vector<uint8> SubscribeBytes(uint16 identifier, std::string_view filter, uint8 quality) {
	std::vector<uint8> bytes = { 0x82U, static_cast<uint8>(2U + 2U + filter.size() + 1U), HighByte(identifier), LowByte(identifier),
		HighByte(static_cast<uint16>(filter.size())), LowByte(static_cast<uint16>(filter.size())) };
	for (char character : filter) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.push_back(quality);
	return bytes;
}


// A SUBACK with the codes given (MQTT 3.1.1 section 3.9).
static std::vector<uint8> SubackBytes(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> bytes = { 0x90U, static_cast<uint8>(2U + codes.size()), HighByte(identifier), LowByte(identifier) };
	bytes.insert(bytes.end(), codes.begin(), codes.end());
	return bytes;
}


// A PUBACK with its Packet Identifier (MQTT 3.1.1 section 3.4).
static std::vector<uint8> PubackBytes(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBLISH at QoS 0 with the topic and the payload given (MQTT 3.1.1 section 3.3).
static std::vector<uint8> PublishAtMostOnce(std::string_view topic, std::initializer_list<uint8> payload) {
	std::vector<uint8> bytes = { 0x30U, static_cast<uint8>(2U + topic.size() + payload.size()), HighByte(static_cast<uint16>(topic.size())),
		LowByte(static_cast<uint16>(topic.size())) };
	for (char character : topic) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.insert(bytes.end(), payload.begin(), payload.end());
	return bytes;
}


// A PUBLISH with the flags given (DUP in bit 3, the QoS in bits 2 and 1, RETAIN in bit 0), with its Packet Identifier (MQTT 3.1.1 section 3.3).
static std::vector<uint8> PublishWithIdentifier(uint8 flags, std::string_view topic, uint16 identifier, std::initializer_list<uint8> payload) {
	std::vector<uint8> bytes = { static_cast<uint8>(0x30U | flags), static_cast<uint8>(2U + topic.size() + 2U + payload.size()),
		HighByte(static_cast<uint16>(topic.size())), LowByte(static_cast<uint16>(topic.size())) };
	for (char character : topic) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.push_back(HighByte(identifier));
	bytes.push_back(LowByte(identifier));
	bytes.insert(bytes.end(), payload.begin(), payload.end());
	return bytes;
}


// The reconnect module alone: a backoff of 1000 ms, doubling to 8000 ms, with no subscriptions and no QoS 1.
using PlainClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).Reconnect(1000U, 8000U).Clock<&SimulatedNowMs>();
}>;


// The same backoff with four subscriptions at QoS 1, for the resubscribe tests.
using SubscribedClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Reconnect(1000U, 8000U)
		.Clock<&SimulatedNowMs>();
}>;


// QoS 1 with the RAM store that keeps the session, for the resend of a kept entry.
using StoreClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>()
		.Reconnect(1000U, 8000U)
		.Clock<&SimulatedNowMs>();
}>;


// The same client as PlainClient without the module: its size is the size of a client without the reconnect module.
using OffClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).Clock<&SimulatedNowMs>();
}>;


// One connection event, with the clock time at which the handler was called.
struct EventRecord {
	Mqtt::ConnectionEvent event = Mqtt::ConnectionEvent::Connected;
	ResultStatus status = ResultStatus::ok;
	uint32 timeMs = 0U;
};


// One delivery report of the QoS 1 module.
struct DeliveryRecord {
	uint16 identifier = 0U;
	ResultStatus status = ResultStatus::ok;
};


static std::vector<EventRecord> events;
static std::vector<DeliveryRecord> deliveries;
static uint32 firstCalls = 0U;
static uint32 secondCalls = 0U;
static PlainClient* publishingClient = nullptr;
static std::vector<ResultStatus> publishStatuses;


// Sets the clock, the recorded events and the counters back, at the start of each test.
static void ResetTest() {
	VhalSim::SetMs(0U);
	events.clear();
	deliveries.clear();
	firstCalls = 0U;
	secondCalls = 0U;
	publishingClient = nullptr;
	publishStatuses.clear();
}


static void RecordEvent(Mqtt::ConnectionEvent event, ResultStatus status) {
	EventRecord record;
	record.event = event;
	record.status = status;
	record.timeMs = SimulatedNowMs();
	events.push_back(record);
}


static void RecordDelivery(uint16 identifier, ResultStatus status) {
	DeliveryRecord record;
	record.identifier = identifier;
	record.status = status;
	deliveries.push_back(record);
}


static void CountFirst(const SubscribedClient::Message& message) {
	(void)message;
	firstCalls++;
}


static void CountSecond(const SubscribedClient::Message& message) {
	(void)message;
	secondCalls++;
}


// The connection handler of the publishing test: it records the event, then publishes from inside the handler.
static void PublishOnEvent(Mqtt::ConnectionEvent event, ResultStatus status) {
	RecordEvent(event, status);
	std::vector<uint8> payload = { 7U };
	publishStatuses.push_back(publishingClient->Publish("a/b", SpanOf(payload)));
}


// The times of the Attempt events, in order.
static std::vector<uint32> AttemptTimes() {
	std::vector<uint32> times;
	for (const EventRecord& record : events) {
		if (record.event == Mqtt::ConnectionEvent::Attempt) {
			times.push_back(record.timeMs);
		}
	}

	return times;
}


// The ConnectOptions of a client, with the Client Identifier "c" and the Clean Session flag given.
template <typename ClientType>
static typename ClientType::ConnectOptions OptionsOf(bool cleanSession) {
	typename ClientType::ConnectOptions options;
	options.clientIdentifier = "c";
	options.cleanSession = cleanSession;
	return options;
}


template <typename ClientType>
static typename ClientType::PublishOptions OptionsAt(Mqtt::QualityOfService quality) {
	typename ClientType::PublishOptions options;
	options.quality = quality;
	return options;
}


// Connects and loses the connection by a peer close, at the clock time now. The reconnect of the caller's client is then armed.
static void ConnectAndLose(PlainClient& client, FakeTransport& transport) {
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<PlainClient>(false)), ResultStatus::ok);
	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;
}


// The first attempt comes initialDelayMs after the loss, and not before (the client's backoff, see Reconnect in ClientBuilder.h).
static void TestFirstAttemptComesAfterTheInitialDelay() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	client.SetConnectionHandler(&RecordEvent);
	ConnectAndLose(client, transport);

	VHAL_CHECK_EQ(client.Poll(999U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(SimulatedNowMs(), 999U);
	VHAL_CHECK_EQ(transport.openCount, 1);
	VHAL_CHECK(AttemptTimes().empty());

	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(1U), ResultStatus::ok);
	VHAL_CHECK_EQ(SimulatedNowMs(), 1000U);
	VHAL_CHECK_EQ(transport.openCount, 2);
	VHAL_CHECK(AttemptTimes() == std::vector<uint32>{ 1000U });
}


// Each failed attempt doubles the delay: the attempts fall 1000, 3000, 7000, then 15000 and 23000, since the delay stays at 8000 after the maximum.
static void TestFailedAttemptsDoubleUpToTheMaximumAndStayThere() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	client.SetConnectionHandler(&RecordEvent);
	ConnectAndLose(client, transport);

	const uint32 expectedAttempts[] = { 1000U, 3000U, 7000U, 15000U, 23000U };
	for (uint32 expected : expectedAttempts) {
		transport.FailOpen(ResultStatus::timeout);
		VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::timeout);
		VHAL_CHECK_EQ(SimulatedNowMs(), expected);
	}

	VHAL_CHECK(AttemptTimes() == std::vector<uint32>(std::begin(expectedAttempts), std::end(expectedAttempts)));
	VHAL_CHECK(!client.IsConnected());
}


// A success resets the delay: after two failures (the next delay would be 4000 ms), the attempt that succeeds at 7000 is followed by a loss, and the
// next attempt comes 1000 ms after that loss, at 8000.
static void TestSuccessfulAttemptResetsTheBackoff() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	client.SetConnectionHandler(&RecordEvent);
	ConnectAndLose(client, transport);

	transport.FailOpen(ResultStatus::timeout);
	VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::timeout);
	transport.FailOpen(ResultStatus::timeout);
	VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::timeout);
	VHAL_CHECK_EQ(SimulatedNowMs(), 3000U);

	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::ok);
	VHAL_CHECK_EQ(SimulatedNowMs(), 7000U);
	VHAL_CHECK(client.IsConnected());

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::ok);
	VHAL_CHECK_EQ(SimulatedNowMs(), 8000U);
	VHAL_CHECK(AttemptTimes() == std::vector<uint32>({ 1000U, 3000U, 7000U, 8000U }));
}


// Disconnect stops the reconnect until the caller's next Connect: Poll returns noConnection at once, and no attempt is made.
static void TestDisconnectStopsReconnecting() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	client.SetConnectionHandler(&RecordEvent);
	ConnectAndLose(client, transport);

	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::noConnection);
	VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(SimulatedNowMs(), 0U);
	VHAL_CHECK_EQ(transport.openCount, 1);
	VHAL_CHECK(AttemptTimes().empty());
}


// A Connect by the caller resets the backoff. After two failures the next attempt is 4000 ms away, but a caller's Connect that fails at 1000 ms
// schedules the next attempt 1000 ms later, at 2000.
static void TestCallerConnectResetsTheBackoff() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	client.SetConnectionHandler(&RecordEvent);
	ConnectAndLose(client, transport);

	transport.FailOpen(ResultStatus::timeout);
	VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::timeout);
	VHAL_CHECK_EQ(SimulatedNowMs(), 1000U);

	transport.FailOpen(ResultStatus::timeout);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<PlainClient>(false)), ResultStatus::timeout);
	VHAL_CHECK_EQ(SimulatedNowMs(), 1000U);

	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(60000U), ResultStatus::ok);
	VHAL_CHECK_EQ(SimulatedNowMs(), 2000U);
	VHAL_CHECK(AttemptTimes() == std::vector<uint32>({ 1000U, 2000U }));
}


// A Poll while the attempt waits returns noConnection when its timeout passes first, at that timeout, and a Poll with a longer timeout makes the
// attempt when it falls due, and returns its status.
static void TestPollWhileWaitingStaysWithinTheNextAttempt() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	ConnectAndLose(client, transport);

	VHAL_CHECK_EQ(client.Poll(400U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(SimulatedNowMs(), 400U);
	VHAL_CHECK_EQ(transport.openCount, 1);

	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(100000U), ResultStatus::ok);
	VHAL_CHECK_EQ(SimulatedNowMs(), 1000U);
}


// A caller's Connect with Clean Session 1 keeps no subscriptions, so the table is empty; with Clean Session 0 a loss keeps them for the attempt.
// After a loss with Clean Session 1, the server has no session: the attempt resubscribes each slot, one SUBSCRIBE at its quality, and the SUBACKs are
// awaited. The handlers still work afterwards.
static void TestCleanSessionOneResubscribesEverySlot() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	SubscribedClient client(transport);
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<SubscribedClient>(true)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountFirst, Mqtt::QualityOfService::AtMostOnce, 1000U), ResultStatus::ok);
	transport.Queue(SubackBytes(2U, { 0x01U }));
	VHAL_CHECK_EQ(client.Subscribe("c/#", &CountSecond, Mqtt::QualityOfService::AtLeastOnce, 1000U), ResultStatus::ok);

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;

	std::size_t position = transport.written.size();
	transport.Queue(ConnackOk());
	transport.Queue(SubackBytes(3U, { 0x00U }));
	transport.Queue(SubackBytes(4U, { 0x01U }));
	VHAL_CHECK_EQ(client.Poll(1000U), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, position) == Join({ ConnectBytes(true), SubscribeBytes(3U, "a/b", 0x00U), SubscribeBytes(4U, "c/#", 0x01U) }));

	transport.Queue(PublishAtMostOnce("a/b", { 1U }));
	transport.Queue(PublishAtMostOnce("c/x", { 2U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(firstCalls, 1U);
	VHAL_CHECK_EQ(secondCalls, 1U);
}


// After a loss with Clean Session 0, the server resumed the session (Session Present 1) and kept the subscriptions (MQTT 3.1.1 section 3.2.2.2), so
// nothing is subscribed again: the attempt writes only its CONNECT, and the subscription still gets its messages.
static void TestSessionPresentOneResubscribesNothing() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	SubscribedClient client(transport);
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<SubscribedClient>(false)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountFirst, Mqtt::QualityOfService::AtMostOnce, 1000U), ResultStatus::ok);

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;

	std::size_t position = transport.written.size();
	transport.Queue(ConnackSessionPresent());
	VHAL_CHECK_EQ(client.Poll(1000U), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, position) == ConnectBytes(false));

	transport.Queue(PublishAtMostOnce("a/b", { 1U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(firstCalls, 1U);
}


// A resubscribe that the server refuses with 0x80 frees its slot: the filter gets no messages, and the other filter, granted, still does.
static void TestRefusedResubscribeFreesItsSlot() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	SubscribedClient client(transport);
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<SubscribedClient>(true)), ResultStatus::ok);

	transport.Queue(SubackBytes(1U, { 0x00U }));
	VHAL_CHECK_EQ(client.Subscribe("a/b", &CountFirst, Mqtt::QualityOfService::AtMostOnce, 1000U), ResultStatus::ok);
	transport.Queue(SubackBytes(2U, { 0x01U }));
	VHAL_CHECK_EQ(client.Subscribe("c/#", &CountSecond, Mqtt::QualityOfService::AtLeastOnce, 1000U), ResultStatus::ok);

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;

	transport.Queue(ConnackOk());
	transport.Queue(SubackBytes(3U, { 0x80U }));
	transport.Queue(SubackBytes(4U, { 0x01U }));
	VHAL_CHECK_EQ(client.Poll(1000U), ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());

	transport.Queue(PublishAtMostOnce("a/b", { 1U }));
	transport.Queue(PublishAtMostOnce("c/x", { 2U }));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(firstCalls, 0U);
	VHAL_CHECK_EQ(secondCalls, 1U);
}


// The connection handler: Connected after the first Connect, then Lost with the close status, then Attempt before the automatic attempt, then
// Connected again once the attempt has connected.
static void TestConnectionHandlerEventOrder() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	client.SetConnectionHandler(&RecordEvent);
	ConnectAndLose(client, transport);

	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(1000U), ResultStatus::ok);

	VHAL_CHECK_EQ(events.size(), static_cast<std::size_t>(4U));
	VHAL_CHECK(events[0].event == Mqtt::ConnectionEvent::Connected && events[0].status == ResultStatus::ok && events[0].timeMs == 0U);
	VHAL_CHECK(events[1].event == Mqtt::ConnectionEvent::Lost && events[1].status == ResultStatus::noConnection && events[1].timeMs == 0U);
	VHAL_CHECK(events[2].event == Mqtt::ConnectionEvent::Attempt && events[2].status == ResultStatus::noConnection && events[2].timeMs == 1000U);
	VHAL_CHECK(events[3].event == Mqtt::ConnectionEvent::Connected && events[3].status == ResultStatus::ok && events[3].timeMs == 1000U);
}


// A handler that publishes: the Publish inside the Connected handler is written, and the Publish inside the Lost and Attempt handlers gets
// noConnection, since the connection is down then.
static void TestConnectionHandlerMayPublish() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	publishingClient = &client;
	client.SetConnectionHandler(&PublishOnEvent);
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<PlainClient>(false)), ResultStatus::ok);
	VHAL_CHECK(transport.written == Join({ ConnectBytes(false), PublishAtMostOnce("a/b", { 7U }) }));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;

	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(publishStatuses.size(), static_cast<std::size_t>(4U));
	VHAL_CHECK(publishStatuses[0] == ResultStatus::ok);
	VHAL_CHECK(publishStatuses[1] == ResultStatus::noConnection);
	VHAL_CHECK(publishStatuses[2] == ResultStatus::noConnection);
	VHAL_CHECK(publishStatuses[3] == ResultStatus::ok);
}


// The clock wraps past 2^32 during the wait. The loss is at 0xFFFFFE00, and the attempt falls 1000 ms later, at 488 after the wrap: the wait and the
// attempt are both right across the wrap, and the attempt is not made early.
static void TestClockWrapsDuringTheWait() {
	ResetTest();
	VhalSim::SetMs(0xFFFFFE00ULL);
	FakeTransport transport;
	transport.advancesSystemClock = true;
	PlainClient client(transport);
	client.SetConnectionHandler(&RecordEvent);
	ConnectAndLose(client, transport);

	VHAL_CHECK_EQ(client.Poll(300U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(SimulatedNowMs(), 0xFFFFFF2CU);
	VHAL_CHECK_EQ(transport.openCount, 1);

	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Poll(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(SimulatedNowMs(), 488U);
	VHAL_CHECK(AttemptTimes() == std::vector<uint32>{ 488U });
}


// A QoS 1 entry that the store keeps across the loss (Clean Session 0) is resent by the automatic attempt with DUP 1, and its PUBACK reports ok.
static void TestQoSOneEntryIsResentByTheReconnect() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	StoreClient client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	transport.Queue(ConnackOk());
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<StoreClient>(false)), ResultStatus::ok);

	std::vector<uint8> payload = { 1U, 2U, 3U };
	Result<uint16> first = client.Publish("a/b", SpanOf(payload), OptionsAt<StoreClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));

	transport.CloseFromPeer();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	transport.peerClosed = false;
	VHAL_CHECK(deliveries.empty());

	std::size_t position = transport.written.size();
	transport.Queue(ConnackSessionPresent());
	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Poll(1000U), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, position) == Join({ ConnectBytes(false), PublishWithIdentifier(0x0AU, "a/b", 1U, { 1U, 2U, 3U }) }));

	VHAL_CHECK_EQ(client.Flush(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
}


// The default delays of the builder, and the sizes: a client without the module is the size of the core, and a client with it holds the copy of the
// ConnectOptions and the connection handler on top of that.
static_assert(Mqtt::ClientBuilder().Reconnect().GetSettings().reconnectInitialDelayMs == 1000U, "MQTT: Reconnect() must default to 1000 ms");
static_assert(Mqtt::ClientBuilder().Reconnect().GetSettings().reconnectMaximumDelayMs == 60000U, "MQTT: Reconnect() must default to 60000 ms");
static_assert(!Mqtt::ClientBuilder().GetSettings().reconnect, "MQTT: the reconnect module must be off by default");
static_assert(sizeof(void*) != 8U || sizeof(OffClient) == 608U, "MQTT: a client without the reconnect module must keep its size of 608 bytes");
static_assert(sizeof(void*) != 8U || sizeof(PlainClient) >= sizeof(OffClient) + sizeof(OffClient::ConnectOptions),
	"MQTT: a client with the reconnect module must hold a copy of the ConnectOptions");


int main() {
	TestFirstAttemptComesAfterTheInitialDelay();
	TestFailedAttemptsDoubleUpToTheMaximumAndStayThere();
	TestSuccessfulAttemptResetsTheBackoff();
	TestDisconnectStopsReconnecting();
	TestCallerConnectResetsTheBackoff();
	TestPollWhileWaitingStaysWithinTheNextAttempt();
	TestCleanSessionOneResubscribesEverySlot();
	TestSessionPresentOneResubscribesNothing();
	TestRefusedResubscribeFreesItsSlot();
	TestConnectionHandlerEventOrder();
	TestConnectionHandlerMayPublish();
	TestClockWrapsDuringTheWait();
	TestQoSOneEntryIsResentByTheReconnect();
	return VhalCheck::Finish("TestClientReconnect");
}
