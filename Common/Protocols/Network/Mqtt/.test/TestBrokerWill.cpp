// The will messages of the MQTT broker over FakeListener and a fake clock (MQTT 3.1.1 sections 3.1.2.5 to 3.1.2.7, 3.1.3.2, 3.1.3.3 and 3.14.4).
// A will is published on a peer close, a keep-alive timeout, a protocol error and a takeover, with the bytes that the subscriber gets. A DISCONNECT
// discards it, and Close() publishes none. A retained will is stored, and the handler sees the client identifier. An invalid will topic closes the
// connection with no CONNACK, and a will too large gets CONNACK 0x03. A will closed during routing goes out after the routing, a chain of two wills
// ends, a slot stays pending while its will waits, and the statistics count the wills. With the module off, the size of the broker is unchanged and
// a will is accepted and ignored.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>


static uint32 willNowMs = 0U;


static uint32 WillNowMs() {
	return willNowMs;
}


// Six connections: the four clients of a broker, and two more for a client that connects once a slot is freed.
using WillListener = FakeListener<6U>;


// Four clients, eight subscriptions of 32 bytes at most, and wills of 32 bytes of topic and 64 of payload at most.
using WillBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<WillListener>().Clock<&WillNowMs>().MaxClients(4U).Subscriptions(8U, 32U).IdleWait(1U).Will(32U, 64U);
}>;


// The same broker with a RAM store, so that a retained will is kept.
using WillRetainedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<WillListener>()
		.Clock<&WillNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Will(32U, 64U)
		.Retained<Mqtt::MemoryRetainedStore<8U, 32U, 64U>>();
}>;


// The module off: the default settings, which are the settings of the broker that TestBrokerRetained.cpp measures.
using OffBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<WillListener>().Clock<&WillNowMs>();
}>;


// The same settings as WillBroker, without Will(): the difference in size is the will storage and the will counters.
using SameSettingsOffBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<WillListener>().Clock<&WillNowMs>().MaxClients(4U).Subscriptions(8U, 32U).IdleWait(1U);
}>;


// A broker without Will() keeps the size of 3232 bytes of TestBrokerRetained.cpp, and its statistics have the ten counters and no will counter.
static_assert(sizeof(void*) != 8U || sizeof(OffBroker) == 3232U, "MQTT: a broker without Will() must keep its size of 3232 bytes");
static_assert(sizeof(OffBroker::Statistics) == 10U * sizeof(uint32), "MQTT: a broker without Will() must have no will counters");
static_assert(sizeof(WillBroker::Statistics) == 13U * sizeof(uint32), "MQTT: a broker with Will() has three will counters");
static_assert(sizeof(void*) != 8U || sizeof(WillBroker) > sizeof(SameSettingsOffBroker), "MQTT: a broker with Will() must hold the will storage");


static void AttachClock(WillListener& listener) {
	listener.clockMs = &willNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &willNowMs;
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


// A UTF-8 string or binary field: its two-byte length, then its bytes (MQTT 1.5.3 and 1.5.4).
static void AppendField(std::vector<uint8>& body, std::string_view field) {
	body.push_back(static_cast<uint8>(field.size() >> 8U));
	body.push_back(static_cast<uint8>(field.size() & 0xFFU));
	body.insert(body.end(), field.begin(), field.end());
}


// A CONNECT with Clean Session 1 and a Keep Alive of 60 seconds, and no will.
static std::vector<uint8> Connect(std::string_view identifier) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// The Will QoS and Will Retain bits of the connect flags (MQTT 3.1.2.5 to 3.1.2.7): QoS 1 is 0x08, and RETAIN is 0x20.
inline constexpr uint8 WillQosOneBits = 0x08U;
inline constexpr uint8 WillRetainBits = 0x20U;


// A CONNECT with Clean Session 1, the Will Flag, the will bits given, and the Keep Alive given. The will's topic and payload follow the Client
// Identifier (MQTT 3.1.2.5 and 3.1.3).
static std::vector<uint8> ConnectWithWill(std::string_view identifier, uint16 keepAliveSeconds, std::string_view willTopic, std::string_view willPayload, uint8 willBits) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, static_cast<uint8>(0x06U | willBits), static_cast<uint8>(keepAliveSeconds >> 8U), static_cast<uint8>(keepAliveSeconds & 0xFFU) });
	AppendField(body, identifier);
	AppendField(body, willTopic);
	AppendField(body, willPayload);
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// CONNACK 0x00 with Session Present 0.
static std::vector<uint8> ConnackAccepted() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// CONNACK 0x03, Server unavailable (MQTT 3.2.2.3).
static std::vector<uint8> ConnackServerUnavailable() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x03U });
}


// A SUBSCRIBE of the filters, each with Requested QoS 0 (MQTT 3.1.1 section 3.8).
static std::vector<uint8> Subscribe(uint16 identifier, std::initializer_list<std::string_view> filters) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (std::string_view filter : filters) {
		AppendField(body, filter);
		body.push_back(0x00U);
	}

	return Concat(Bytes({ 0x82U, static_cast<uint8>(body.size()) }), body);
}


// A SUBACK with the packet identifier and the return codes (MQTT 3.1.1 section 3.9).
static std::vector<uint8> Suback(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	body.insert(body.end(), codes.begin(), codes.end());
	return Concat(Bytes({ 0x90U, static_cast<uint8>(body.size()) }), body);
}


// A PUBLISH with the flags given (QoS and RETAIN), the topic, the packet identifier when the QoS is above 0, and the payload (section 3.3).
static std::vector<uint8> PublishBytes(uint8 flags, std::string_view topic, uint16 identifier, std::string_view payload) {
	std::vector<uint8> body;
	AppendField(body, topic);
	if ((flags & 0x06U) != 0U) {
		body.push_back(static_cast<uint8>(identifier >> 8U));
		body.push_back(static_cast<uint8>(identifier & 0xFFU));
	}

	body.insert(body.end(), payload.begin(), payload.end());
	return Concat(Bytes({ static_cast<uint8>(0x30U | flags), static_cast<uint8>(body.size()) }), body);
}


// DISCONNECT (section 3.14).
static std::vector<uint8> Disconnect() {
	return Bytes({ 0xE0U, 0x00U });
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out.
static std::size_t OfferClient(WillListener& listener, const std::vector<uint8>& connect) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(connect);
	return index;
}


static std::size_t ConnectClient(WillListener& listener, std::string_view identifier) {
	return OfferClient(listener, Connect(identifier));
}


// Queues bytes on the connection of a client.
static void Queue(WillListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled. The idle wait moves the clock, so the pass ends.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// The handler's record of the last message, and the number of calls. The template takes the broker type, since each broker has its own Message.
static uint32 handlerCalls = 0U;
static std::string recordedTopic;
static std::string recordedPayload;
static std::string recordedIdentifier;
static bool recordedRetain = false;
static Mqtt::QualityOfService recordedQuality = Mqtt::QualityOfService::AtMostOnce;


template <typename BrokerType>
static void RecordMessage(const typename BrokerType::Message& message) {
	handlerCalls++;
	recordedTopic = std::string(message.topic);
	recordedPayload.assign(reinterpret_cast<const char*>(message.payload.data()), message.payload.size());
	recordedIdentifier = std::string(message.clientIdentifier);
	recordedRetain = message.retain;
	recordedQuality = message.quality;
}


// The handler of the chain tests: it records how many wills wait when a will is about to be published, for the will's topic.
static WillBroker* observedBroker = nullptr;
static std::size_t pendingWhenFirstWillPublished = 0U;
static std::size_t pendingWhenSecondWillPublished = 0U;


static void ObservePendingWills(const WillBroker::Message& message) {
	if (message.topic == "dead/x") {
		pendingWhenFirstWillPublished = observedBroker->GetPendingWillCount();
	} else if (message.topic == "dead/y") {
		pendingWhenSecondWillPublished = observedBroker->GetPendingWillCount();
	}
}


// A client's will is published when its connection closes by a peer, and the watcher that subscribed gets it with the bytes of a PUBLISH at QoS 0
// with RETAIN 0 (MQTT-3.1.2-8 and MQTT-3.3.1-9). The device's own CONNECT gets its CONNACK, and it is closed.
static void TestWillIsPublishedOnPeerClose() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t watcher = ConnectClient(listener, "watcher");
	Queue(listener, watcher, Subscribe(1U, { "dev/#" }));
	Serve(broker);

	std::size_t device = OfferClient(listener, ConnectWithWill("device", 60U, "dev/status", "gone", 0x00U));
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetClientCount(), 2U);
	VHAL_CHECK_EQ(broker.GetPendingWillCount(), 0U);

	listener.connections[device].CloseFromPeer();
	Serve(broker);

	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), PublishBytes(0x00U, "dev/status", 0U, "gone"));
	VHAL_CHECK(SameBytes(listener.connections[watcher].written, expected));
	VHAL_CHECK(!listener.connections[device].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByPeer, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
}


// A keep-alive timeout closes the device after 1.5 times its Keep Alive, and its will is published as for a peer close (MQTT 3.1.2.10).
// The watcher has a Keep Alive of 60 seconds, so it is not closed.
static void TestWillIsPublishedOnKeepAliveTimeout() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t watcher = ConnectClient(listener, "watcher");
	Queue(listener, watcher, Subscribe(1U, { "dev/#" }));
	Serve(broker);

	std::size_t device = OfferClient(listener, ConnectWithWill("device", 1U, "dev/status", "lost", 0x00U));
	Serve(broker);

	willNowMs = 2000U;
	Serve(broker);

	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), PublishBytes(0x00U, "dev/status", 0U, "lost"));
	VHAL_CHECK(SameBytes(listener.connections[watcher].written, expected));
	VHAL_CHECK(!listener.connections[device].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTimeout, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
}


// A packet a server never receives (CONNACK, MQTT-4.8.0-1) is a protocol error, and the device's will is published (MQTT 3.1.2.5, the list
// says the server closes the connection because of a protocol error).
static void TestWillIsPublishedOnProtocolError() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t watcher = ConnectClient(listener, "watcher");
	Queue(listener, watcher, Subscribe(1U, { "dev/#" }));
	Serve(broker);

	std::size_t device = OfferClient(listener, ConnectWithWill("device", 60U, "dev/status", "broken", 0x00U));
	Serve(broker);
	Queue(listener, device, ConnackAccepted());
	Serve(broker);

	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), PublishBytes(0x00U, "dev/status", 0U, "broken"));
	VHAL_CHECK(SameBytes(listener.connections[watcher].written, expected));
	VHAL_CHECK(!listener.connections[device].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
}


// A takeover closes the older connection of the identifier (MQTT-3.1.4-2), and its will is published. The takeover itself is not counted as an
// error, so only the will is counted. The new connection is accepted and stays connected.
static void TestWillIsPublishedOnTakeover() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t watcher = ConnectClient(listener, "watcher");
	Queue(listener, watcher, Subscribe(1U, { "dev/#" }));
	Serve(broker);

	std::size_t first = OfferClient(listener, ConnectWithWill("dup", 60U, "dev/status", "taken", 0x00U));
	Serve(broker);

	std::size_t second = ConnectClient(listener, "dup");
	Serve(broker);

	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(1U, { 0x00U })), PublishBytes(0x00U, "dev/status", 0U, "taken"));
	VHAL_CHECK(SameBytes(listener.connections[watcher].written, expected));
	VHAL_CHECK(!listener.connections[first].IsOpen());
	VHAL_CHECK(listener.connections[second].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[second].written, ConnackAccepted()));
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 0U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 2U);
}


// A DISCONNECT discards the will without publishing it (MQTT-3.1.2-10, MQTT-3.14.4-3). The watcher gets only its CONNACK and SUBACK, and the discard
// is counted in willsDiscarded.
static void TestDisconnectDiscardsTheWill() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t watcher = ConnectClient(listener, "watcher");
	Queue(listener, watcher, Subscribe(1U, { "dev/#" }));
	Serve(broker);

	std::size_t device = OfferClient(listener, ConnectWithWill("device", 60U, "dev/status", "gone", 0x00U));
	Serve(broker);
	Queue(listener, device, Disconnect());
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[watcher].written, Concat(ConnackAccepted(), Suback(1U, { 0x00U }))));
	VHAL_CHECK(!listener.connections[device].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().willsDiscarded, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByPeer, 0U);
	VHAL_CHECK_EQ(broker.GetPendingWillCount(), 0U);
}


// Close() is the application's shutdown, and it publishes no will. Every connection is closed, the watcher gets nothing after its SUBACK, and
// willsPublished stays at zero.
static void TestCloseDoesNotPublishTheWill() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t watcher = ConnectClient(listener, "watcher");
	Queue(listener, watcher, Subscribe(1U, { "dev/#" }));
	Serve(broker);

	std::size_t device = OfferClient(listener, ConnectWithWill("device", 60U, "dev/status", "shutdown", 0x00U));
	Serve(broker);

	VHAL_CHECK(broker.Close() == ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[watcher].written, Concat(ConnackAccepted(), Suback(1U, { 0x00U }))));
	VHAL_CHECK(!listener.connections[device].IsOpen());
	VHAL_CHECK(!listener.connections[watcher].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 0U);
	VHAL_CHECK_EQ(broker.GetPendingWillCount(), 0U);
}


// A retained will with RETAIN 1 is stored when it is published (MQTT-3.1.2-17). Its QoS 1 is kept in the message the handler gets, and a
// subscriber that comes later gets the stored message with RETAIN 1, at QoS 0 as every delivery is.
static void TestRetainedWillIsStored() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillRetainedBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage<WillRetainedBroker>);
	handlerCalls = 0U;

	std::size_t device = OfferClient(listener, ConnectWithWill("sensor", 60U, "dev/retained", "1", WillQosOneBits | WillRetainBits));
	Serve(broker);
	listener.connections[device].CloseFromPeer();
	Serve(broker);

	VHAL_CHECK_EQ(handlerCalls, 1U);
	VHAL_CHECK(recordedTopic == "dev/retained");
	VHAL_CHECK(recordedPayload == "1");
	VHAL_CHECK(recordedRetain);
	VHAL_CHECK(recordedQuality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);

	std::size_t late = ConnectClient(listener, "late");
	Queue(listener, late, Subscribe(2U, { "dev/#" }));
	Serve(broker);

	const std::vector<uint8> expected = Concat(Concat(ConnackAccepted(), Suback(2U, { 0x00U })), PublishBytes(0x01U, "dev/retained", 0U, "1"));
	VHAL_CHECK(SameBytes(listener.connections[late].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 1U);
}


// The handler sees the will with the client identifier of the device, the topic and the payload, with RETAIN 0 and QoS 0 (MQTT 3.1.2.5 and
// MQTT-3.1.2-16). The handler runs before the will is routed.
static void TestHandlerSeesTheWillWithTheClientIdentifier() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage<WillBroker>);
	handlerCalls = 0U;

	std::size_t device = OfferClient(listener, ConnectWithWill("sensor-7", 60U, "dev/status", "x", 0x00U));
	Serve(broker);
	listener.connections[device].CloseFromPeer();
	Serve(broker);

	VHAL_CHECK_EQ(handlerCalls, 1U);
	VHAL_CHECK(recordedIdentifier == "sensor-7");
	VHAL_CHECK(recordedTopic == "dev/status");
	VHAL_CHECK(recordedPayload == "x");
	VHAL_CHECK(!recordedRetain);
	VHAL_CHECK(recordedQuality == Mqtt::QualityOfService::AtMostOnce);
}


// A will topic that is not a Topic Name (a wildcard, or an empty string) is refused by the CONNECT decoder (MQTT-3.1.3-10, MQTT-4.7.1-1 and
// MQTT-4.7.3-1). The connection is closed with no CONNACK, and it is counted as a protocol error.
static void TestInvalidWillTopicClosesWithoutConnack() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t wildcard = OfferClient(listener, ConnectWithWill("wild", 60U, "dev/#", "x", 0x00U));
	std::size_t empty = OfferClient(listener, ConnectWithWill("empty", 60U, "", "x", 0x00U));
	Serve(broker);

	VHAL_CHECK(listener.connections[wildcard].written.empty());
	VHAL_CHECK(listener.connections[empty].written.empty());
	VHAL_CHECK(!listener.connections[wildcard].IsOpen());
	VHAL_CHECK(!listener.connections[empty].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 0U);
}


// A will whose topic or payload is larger than the slot's storage gets CONNACK 0x03 and the connection is closed (section 3.2.2.3). The refusal is
// counted in willsRefused and in refused. A will that exactly fits is accepted.
static void TestWillTooLargeIsRefusedWithServerUnavailable() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t longTopic = OfferClient(listener, ConnectWithWill("big", 60U, std::string(33U, 't'), "x", 0x00U));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[longTopic].written, ConnackServerUnavailable()));
	VHAL_CHECK(!listener.connections[longTopic].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().willsRefused, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 1U);

	std::size_t longPayload = OfferClient(listener, ConnectWithWill("bigger", 60U, "ok/t", std::string(65U, 'p'), 0x00U));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[longPayload].written, ConnackServerUnavailable()));
	VHAL_CHECK_EQ(broker.GetStatistics().willsRefused, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().refused, 2U);

	std::size_t fits = OfferClient(listener, ConnectWithWill("fits", 60U, std::string(32U, 't'), std::string(64U, 'p'), 0x00U));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[fits].written, ConnackAccepted()));
	VHAL_CHECK(listener.connections[fits].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsRefused, 2U);
}


// A device is closed by a failed write during the routing of a message, and its will is published after the routing. The other subscriber gets the
// whole message first, then the will (the will waits in its slot, PublishPendingWills). The publisher is not affected.
static void TestWillClosedDuringRoutingGoesOutAfterIt() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t device = OfferClient(listener, ConnectWithWill("s", 60U, "m/gone", "bye", 0x00U));
	std::size_t other = ConnectClient(listener, "t");
	std::size_t publisher = ConnectClient(listener, "p");
	Queue(listener, device, Subscribe(1U, { "m/#" }));
	Queue(listener, other, Subscribe(2U, { "#" }));
	Serve(broker);

	listener.connections[device].FailWrite(ResultStatus::timeout);
	Queue(listener, publisher, PublishBytes(0x00U, "m/x", 0U, "data"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(
		Concat(ConnackAccepted(), Suback(2U, { 0x00U })),
		Concat(PublishBytes(0x00U, "m/x", 0U, "data"), PublishBytes(0x00U, "m/gone", 0U, "bye")));
	VHAL_CHECK(!listener.connections[device].IsOpen());
	VHAL_CHECK(listener.connections[publisher].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[other].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTransportError, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 2U);
	VHAL_CHECK_EQ(broker.GetPendingWillCount(), 0U);
}


// A chain of two wills (the drain of PublishPendingWills): X's write fails during the routing of a message, so X's will waits and is published
// after the routing. That will's routing closes Y, whose write fails too, so Y's will waits and is published next. Each slot publishes one will,
// and the drain ends. The watcher gets the message, then the two wills in that order.
static void TestChainOfTwoWillsTerminates() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t x = OfferClient(listener, ConnectWithWill("x", 60U, "chain/x", "x", 0x00U));
	std::size_t y = OfferClient(listener, ConnectWithWill("y", 60U, "chain/y", "y", 0x00U));
	std::size_t watcher = ConnectClient(listener, "watcher");
	std::size_t publisher = ConnectClient(listener, "p");
	Queue(listener, x, Subscribe(1U, { "t/x" }));
	Queue(listener, y, Subscribe(2U, { "chain/#" }));
	Queue(listener, watcher, Subscribe(3U, { "#" }));
	Serve(broker);

	listener.connections[x].FailWrite(ResultStatus::timeout);
	listener.connections[y].FailWrite(ResultStatus::timeout);
	Queue(listener, publisher, PublishBytes(0x00U, "t/x", 0U, "1"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(
		Concat(Concat(Concat(ConnackAccepted(), Suback(3U, { 0x00U })), PublishBytes(0x00U, "t/x", 0U, "1")), PublishBytes(0x00U, "chain/x", 0U, "x")),
		PublishBytes(0x00U, "chain/y", 0U, "y"));
	VHAL_CHECK(SameBytes(listener.connections[watcher].written, expected));
	VHAL_CHECK(!listener.connections[x].IsOpen());
	VHAL_CHECK(!listener.connections[y].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTransportError, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 3U);
	VHAL_CHECK_EQ(broker.GetPendingWillCount(), 0U);
}


// Two slots whose writes fail close in the same routing, so both wills wait. A slot whose will is pending is not free, and it is not reused before
// its will is out: the handler of the first will sees both waiting, and the handler of the second sees one. Both wills then go out, after the
// routing, to the watcher, which also gets the routed message first.
static void TestPendingWillsHoldTheirSlotsUntilPublished() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);
	observedBroker = &broker;
	broker.SetMessageHandler(&ObservePendingWills);
	pendingWhenFirstWillPublished = 0U;
	pendingWhenSecondWillPublished = 0U;

	std::size_t first = OfferClient(listener, ConnectWithWill("first", 60U, "dead/x", "a", 0x00U));
	std::size_t second = OfferClient(listener, ConnectWithWill("second", 60U, "dead/y", "b", 0x00U));
	std::size_t publisher = ConnectClient(listener, "p");
	std::size_t watcher = ConnectClient(listener, "w");
	Queue(listener, first, Subscribe(1U, { "t/x" }));
	Queue(listener, second, Subscribe(2U, { "t/x" }));
	Queue(listener, watcher, Subscribe(3U, { "#" }));
	Serve(broker);

	listener.connections[first].FailWrite(ResultStatus::timeout);
	listener.connections[second].FailWrite(ResultStatus::timeout);
	Queue(listener, publisher, PublishBytes(0x00U, "t/x", 0U, "1"));
	Serve(broker);

	VHAL_CHECK_EQ(pendingWhenFirstWillPublished, 2U);
	VHAL_CHECK_EQ(pendingWhenSecondWillPublished, 1U);
	VHAL_CHECK_EQ(broker.GetPendingWillCount(), 0U);
	const std::vector<uint8> expected = Concat(
		Concat(Concat(Concat(ConnackAccepted(), Suback(3U, { 0x00U })), PublishBytes(0x00U, "t/x", 0U, "1")), PublishBytes(0x00U, "dead/x", 0U, "a")),
		PublishBytes(0x00U, "dead/y", 0U, "b"));
	VHAL_CHECK(SameBytes(listener.connections[watcher].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 2U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 2U);

	// The freed slots take new clients: the next client is accepted into one of them.
	std::size_t late = ConnectClient(listener, "late");
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[late].written, ConnackAccepted()));
	VHAL_CHECK_EQ(broker.GetClientCount(), 3U);
	observedBroker = nullptr;
}


// The three will counters: a will published, a will discarded by a DISCONNECT, and a will refused for its size. Each is counted once, and the
// other closes keep their own counters.
static void TestStatisticsCountTheWills() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	WillBroker broker(listener);

	std::size_t published = OfferClient(listener, ConnectWithWill("a", 60U, "s/a", "1", 0x00U));
	std::size_t discarded = OfferClient(listener, ConnectWithWill("b", 60U, "s/b", "2", 0x00U));
	Serve(broker);
	Queue(listener, discarded, Disconnect());
	listener.connections[published].CloseFromPeer();
	Serve(broker);

	std::size_t refused = OfferClient(listener, ConnectWithWill("c", 60U, std::string(40U, 't'), "3", 0x00U));
	Serve(broker);

	const WillBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.willsPublished, 1U);
	VHAL_CHECK_EQ(statistics.willsDiscarded, 1U);
	VHAL_CHECK_EQ(statistics.willsRefused, 1U);
	VHAL_CHECK_EQ(statistics.accepted, 2U);
	VHAL_CHECK_EQ(statistics.refused, 1U);
	VHAL_CHECK_EQ(statistics.closedByPeer, 1U);
	VHAL_CHECK_EQ(statistics.closedByProtocolError, 0U);
	VHAL_CHECK(!listener.connections[refused].IsOpen());
}


// With the module off, a will in CONNECT is accepted and it is ignored: the device gets CONNACK 0x00, and no will is published when it is closed
// by its peer. The watcher gets its SUBACK and nothing else.
static void TestModuleOffAcceptsAndIgnoresTheWill() {
	willNowMs = 0U;
	WillListener listener;
	AttachClock(listener);
	OffBroker broker(listener);

	std::size_t watcher = ConnectClient(listener, "watcher");
	Queue(listener, watcher, Subscribe(1U, { "dev/#" }));
	Serve(broker);

	std::size_t device = OfferClient(listener, ConnectWithWill("device", 60U, "dev/status", "gone", WillRetainBits));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[device].written, ConnackAccepted()));
	VHAL_CHECK_EQ(broker.GetStatistics().accepted, 2U);

	listener.connections[device].CloseFromPeer();
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[watcher].written, Concat(ConnackAccepted(), Suback(1U, { 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByPeer, 1U);
	VHAL_CHECK_EQ(broker.GetPendingWillCount(), 0U);
}


int main() {
	TestWillIsPublishedOnPeerClose();
	TestWillIsPublishedOnKeepAliveTimeout();
	TestWillIsPublishedOnProtocolError();
	TestWillIsPublishedOnTakeover();
	TestDisconnectDiscardsTheWill();
	TestCloseDoesNotPublishTheWill();
	TestRetainedWillIsStored();
	TestHandlerSeesTheWillWithTheClientIdentifier();
	TestInvalidWillTopicClosesWithoutConnack();
	TestWillTooLargeIsRefusedWithServerUnavailable();
	TestWillClosedDuringRoutingGoesOutAfterIt();
	TestChainOfTwoWillsTerminates();
	TestPendingWillsHoldTheirSlotsUntilPublished();
	TestStatisticsCountTheWills();
	TestModuleOffAcceptsAndIgnoresTheWill();
	return VhalCheck::Finish("TestBrokerWill");
}
