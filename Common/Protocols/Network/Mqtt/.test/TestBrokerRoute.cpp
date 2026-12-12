// The routing of the MQTT broker over FakeListener and a fake clock: SUBSCRIBE and its SUBACK (the return codes in order, a full pool, the same
// filter replaced), UNSUBSCRIBE and its UNSUBACK, the routing to overlapping subscribers at one copy each, the publisher subscribed to its own
// topic, the $ rule, RETAIN 0 on forwarding, QoS 1 in and out, QoS 2 that closes, an invalid Topic Name, the largest payload that fits, a
// subscriber whose write fails, the publisher closed by its own routing, the entries freed when a slot closes, the message handler, the
// application's Publish, a handler that calls Publish, Poll and Close, the statistics, and a broker with no subscriptions.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/BrokerSubscriptions.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>


static uint32 routeNowMs = 0U;


static uint32 RouteNowMs() {
	return routeNowMs;
}


// The listener of every broker here: four connections, which the test offers one at a time, in the order of the calls to Offer.
using RouteListener = FakeListener<4U>;


// Four clients, eight subscriptions of 16 bytes at most, and an idle wait of 1 ms.
using RouteBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<RouteListener>().Clock<&RouteNowMs>().MaxClients(4U).Subscriptions(8U, 16U).IdleWait(1U);
}>;


// Two subscriptions in all, for a full pool.
using PoolBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<RouteListener>().Clock<&RouteNowMs>().MaxClients(4U).Subscriptions(2U, 16U).IdleWait(1U);
}>;


// No subscriptions at all: the pool is an empty class.
using NoPoolBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<RouteListener>().Clock<&RouteNowMs>().MaxClients(4U).Subscriptions(0U).IdleWait(1U);
}>;


static_assert(std::is_empty_v<Mqtt::BrokerSubscriptionPool<0U, 64U>>, "A pool of 0 entries must be an empty class");
static_assert(!std::is_empty_v<Mqtt::BrokerSubscriptionPool<16U, 64U>>, "A pool with entries must hold them");


// Every transport of the listener reads the fake clock.
static void AttachClock(RouteListener& listener) {
	listener.clockMs = &routeNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &routeNowMs;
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


static std::span<const uint8> AsBytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8*>(text.data()), text.size());
}


// A CONNECT with Clean Session 1 and a Keep Alive of 60 seconds, for the identifier given.
static std::vector<uint8> Connect(std::string_view identifier) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// CONNACK 0x00 with Session Present 0.
static std::vector<uint8> ConnackAccepted() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// A SUBSCRIBE of the filters, each with Requested QoS 0 (MQTT 3.1.1 section 3.8).
static std::vector<uint8> Subscribe(uint16 identifier, std::initializer_list<std::string_view> filters) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (std::string_view filter : filters) {
		body.push_back(static_cast<uint8>(filter.size() >> 8U));
		body.push_back(static_cast<uint8>(filter.size() & 0xFFU));
		body.insert(body.end(), filter.begin(), filter.end());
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


// An UNSUBSCRIBE of the filters (MQTT 3.1.1 section 3.10).
static std::vector<uint8> Unsubscribe(uint16 identifier, std::initializer_list<std::string_view> filters) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (std::string_view filter : filters) {
		body.push_back(static_cast<uint8>(filter.size() >> 8U));
		body.push_back(static_cast<uint8>(filter.size() & 0xFFU));
		body.insert(body.end(), filter.begin(), filter.end());
	}

	return Concat(Bytes({ 0xA2U, static_cast<uint8>(body.size()) }), body);
}


// An UNSUBACK with the packet identifier (MQTT 3.1.1 section 3.11).
static std::vector<uint8> Unsuback(uint16 identifier) {
	return Bytes({ 0xB0U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A PUBACK with the packet identifier (MQTT 3.1.1 section 3.4).
static std::vector<uint8> Puback(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A PUBLISH with the flags given (QoS and RETAIN), the topic, the packet identifier when the QoS is above 0, and the payload (section 3.3).
static std::vector<uint8> PublishBytes(uint8 flags, std::string_view topic, uint16 identifier, std::string_view payload) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(topic.size() >> 8U), static_cast<uint8>(topic.size() & 0xFFU) });
	body.insert(body.end(), topic.begin(), topic.end());
	if ((flags & 0x06U) != 0U) {
		body.push_back(static_cast<uint8>(identifier >> 8U));
		body.push_back(static_cast<uint8>(identifier & 0xFFU));
	}

	body.insert(body.end(), payload.begin(), payload.end());
	return Concat(Bytes({ static_cast<uint8>(0x30U | flags), static_cast<uint8>(body.size()) }), body);
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out.
static std::size_t ConnectClient(RouteListener& listener, std::string_view identifier) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(Connect(identifier));
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(RouteListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled. The idle wait moves the clock, so the pass ends.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// The message handler's record of the last message, and the number of calls.
static uint32 handlerCalls = 0U;
static std::string recordedTopic;
static std::string recordedPayload;
static std::string recordedIdentifier;
static bool recordedRetain = false;
static Mqtt::QualityOfService recordedQuality = Mqtt::QualityOfService::AtMostOnce;


static void RecordMessage(const RouteBroker::Message& message) {
	handlerCalls++;
	recordedTopic = std::string(message.topic);
	recordedPayload.assign(reinterpret_cast<const char*>(message.payload.data()), message.payload.size());
	recordedIdentifier = std::string(message.clientIdentifier);
	recordedRetain = message.retain;
	recordedQuality = message.quality;
}


// The broker and the result of the Publish or Poll that a handler made.
static RouteBroker* handlerBroker = nullptr;
static ResultStatus handlerPublishResult = ResultStatus::ok;
static ResultStatus handlerPollResult = ResultStatus::ok;
static ResultStatus handlerCloseResult = ResultStatus::ok;


static void ReplyToMessage(const RouteBroker::Message& message) {
	(void)message;
	handlerPublishResult = handlerBroker->Publish("echo", AsBytes("pong"));
}


static void TryReentering(const RouteBroker::Message& message) {
	(void)message;
	handlerPollResult = handlerBroker->Poll(0U);
	handlerCloseResult = handlerBroker->Close();
}


// SUBSCRIBE of three filters, one invalid, one too long, and one that fits: the return codes come in the same order (MQTT 3.8.4, 3.9.3).
static void TestSubscribeReturnCodesFollowTheFilters() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t client = ConnectClient(listener, "a");
	Queue(listener, client, Subscribe(7U, { "a/#/b", "sensor/temperature", "sensor/a" }));
	Serve(broker);

	// The filter "sensor/temperature" has 18 bytes, and the broker takes 16.
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Suback(7U, { 0x80U, 0x80U, 0x00U }));
	VHAL_CHECK(SameBytes(listener.connections[client].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 2U);
}


// A full pool refuses the filter that has no entry left (MQTT 3.8.4-5). The pool is shared by the clients.
static void TestFullPoolRefusesWithFailure() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	PoolBroker broker(listener);

	std::size_t first = ConnectClient(listener, "a");
	std::size_t second = ConnectClient(listener, "b");
	Queue(listener, first, Subscribe(1U, { "a", "b" }));
	Serve(broker);
	Queue(listener, second, Subscribe(2U, { "c" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[first].written, Concat(ConnackAccepted(), Suback(1U, { 0x00U, 0x00U }))));
	VHAL_CHECK(SameBytes(listener.connections[second].written, Concat(ConnackAccepted(), Suback(2U, { 0x80U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 1U);
}


// A filter identical to one the client holds replaces it, so it takes no second entry (MQTT 3.8.4-3). The pool has 8 entries: the filter "a/b"
// once and seven more fit, and the eighth other filter is refused.
static void TestSameFilterIsReplacedNotAdded() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "a/b" }));
	Queue(listener, subscriber, Subscribe(2U, { "a/b" }));
	Queue(listener, subscriber, Subscribe(3U, { "a/b" }));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(4U, { "f1", "f2", "f3", "f4", "f5", "f6", "f7" }));
	Serve(broker);
	Queue(listener, subscriber, Subscribe(5U, { "f8" }));
	Serve(broker);

	std::vector<uint8> expected = ConnackAccepted();
	expected = Concat(expected, Suback(1U, { 0x00U }));
	expected = Concat(expected, Suback(2U, { 0x00U }));
	expected = Concat(expected, Suback(3U, { 0x00U }));
	expected = Concat(expected, Suback(4U, { 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U }));
	expected = Concat(expected, Suback(5U, { 0x80U }));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 1U);

	// One copy of a message on "a/b", because the three SUBSCRIBEs made one entry.
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x00U, "a/b", 0U, "x"));
	Serve(broker);
	const std::vector<uint8> routed = PublishBytes(0x00U, "a/b", 0U, "x");
	std::vector<uint8> written = listener.connections[subscriber].written;
	VHAL_CHECK(written.size() >= routed.size());
	VHAL_CHECK(SameBytes(std::span<const uint8>(written).last(routed.size()), routed));
	VHAL_CHECK(SameBytes(listener.connections[publisher].written, ConnackAccepted()));
}


// UNSUBSCRIBE of a known filter and of an unknown one: each UNSUBACK carries its identifier, and the known filter stops routing (MQTT 3.10.4).
static void TestUnsubscribeAnswersEveryRequest() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "a/b", "c" }));
	Queue(listener, subscriber, Unsubscribe(9U, { "a/b" }));
	Queue(listener, subscriber, Unsubscribe(10U, { "nothing" }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x00U, "a/b", 0U, "gone"));
	Queue(listener, publisher, PublishBytes(0x00U, "c", 0U, "kept"));
	Serve(broker);

	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U, 0x00U }),
		Concat(Unsuback(9U), Concat(Unsuback(10U), PublishBytes(0x00U, "c", 0U, "kept")))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 1U);
}


// Two subscribers with overlapping filters each get the message once; a client that does not match gets nothing (MQTT 3.3.5).
static void TestOverlappingSubscribersGetOneCopyEach() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t first = ConnectClient(listener, "first");
	std::size_t second = ConnectClient(listener, "second");
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, first, Subscribe(1U, { "sport/#", "sport/tennis" }));
	Queue(listener, second, Subscribe(1U, { "#" }));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "sport/tennis", 0U, "ace"));
	Serve(broker);

	const std::vector<uint8> routed = PublishBytes(0x00U, "sport/tennis", 0U, "ace");
	VHAL_CHECK(SameBytes(listener.connections[first].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U, 0x00U }), routed))));
	VHAL_CHECK(SameBytes(listener.connections[second].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), routed))));
	VHAL_CHECK(SameBytes(listener.connections[publisher].written, ConnackAccepted()));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 2U);
}


// A client subscribed to its own topic gets its own message, once (MQTT 3.1.1 has no "no local").
static void TestPublisherSubscribedToItsOwnTopicGetsItsMessage() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t client = ConnectClient(listener, "self");
	Queue(listener, client, Subscribe(1U, { "#" }));
	Queue(listener, client, PublishBytes(0x00U, "x", 0U, "p"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), PublishBytes(0x00U, "x", 0U, "p")))));
}


// A topic that begins with $ is not matched by a filter that begins with #, and is matched by one that begins with $SYS (MQTT 4.7.2).
static void TestDollarTopicIsNotMatchedByHash() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t everything = ConnectClient(listener, "all");
	std::size_t system = ConnectClient(listener, "sys");
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, everything, Subscribe(1U, { "#" }));
	Queue(listener, system, Subscribe(1U, { "$SYS/#" }));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "$SYS/x", 0U, "u"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[everything].written, Concat(ConnackAccepted(), Suback(1U, { 0x00U }))));
	VHAL_CHECK(SameBytes(listener.connections[system].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), PublishBytes(0x00U, "$SYS/x", 0U, "u")))));
}


// A forwarded message has RETAIN 0, even when the publisher set it (MQTT-3.3.1-9). A retained message is routed and not stored, so a later
// subscriber gets none (the retained storage is a later module).
static void TestForwardedMessageHasRetainZeroAndIsNotStored() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "r" }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x01U, "r", 0U, "v"));
	Serve(broker);
	std::size_t late = ConnectClient(listener, "late");
	Queue(listener, late, Subscribe(1U, { "r" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), PublishBytes(0x00U, "r", 0U, "v")))));
	VHAL_CHECK(SameBytes(listener.connections[late].written, Concat(ConnackAccepted(), Suback(1U, { 0x00U }))));
}


// QoS 1 in: PUBACK with the packet identifier, then the message is routed at QoS 0 (MQTT 4.3.2, MQTT 3.8.4).
static void TestQualityOneIsAcknowledgedAndRoutedAtQualityZero() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "q" }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x02U, "q", 5U, "pl"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Puback(5U))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), PublishBytes(0x00U, "q", 0U, "pl")))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 1U);
}


// QoS 2 in: the connection is closed, and the close is counted. Nothing is routed (the QoS 2 module adds PUBREC, PUBREL and PUBCOMP).
static void TestQualityTwoClosesTheConnection() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x04U, "q", 6U, "x"));
	Serve(broker);

	VHAL_CHECK(!listener.connections[publisher].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[publisher].written, ConnackAccepted()));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByQualityOfServiceTwo, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 0U);
}


// A Topic Name with a wildcard, and an empty one, close the connection (MQTT-3.3.2-2, MQTT-4.7.3-1).
static void TestInvalidTopicNameClosesTheConnection() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t wildcard = ConnectClient(listener, "wild");
	std::size_t empty = ConnectClient(listener, "empty");
	Queue(listener, wildcard, PublishBytes(0x00U, "a/+", 0U, "x"));
	Queue(listener, empty, PublishBytes(0x00U, "", 0U, "x"));
	Serve(broker);

	VHAL_CHECK(!listener.connections[wildcard].IsOpen());
	VHAL_CHECK(!listener.connections[empty].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 0U);
}


// The largest packet that fits the 256-byte buffer is a PUBLISH with a one-byte topic and a payload of 250 bytes: its Remaining Length is 253,
// three bytes in the fixed header, and the packet is 256 bytes. It is routed whole. A payload of 251 bytes makes a 257-byte packet, which the
// receiver refuses, and that closes the publisher.
static void TestLargestPayloadThatFitsIsRouted() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	std::size_t fits = ConnectClient(listener, "fits");
	std::size_t tooLarge = ConnectClient(listener, "large");
	Queue(listener, subscriber, Subscribe(1U, { "t" }));
	Serve(broker);

	const std::vector<uint8> payload250(250U, 0x5AU);
	const std::vector<uint8> packet256 = Concat(Bytes({ 0x30U, 0xFDU, 0x01U, 0x00U, 0x01U, 't' }), payload250);
	Queue(listener, fits, packet256);

	const std::vector<uint8> payload251(251U, 0x5AU);
	const std::vector<uint8> packet257 = Concat(Bytes({ 0x30U, 0xFEU, 0x01U, 0x00U, 0x01U, 't' }), payload251);
	Queue(listener, tooLarge, packet257);
	Serve(broker);

	VHAL_CHECK_EQ(packet256.size(), 256U);
	VHAL_CHECK(listener.connections[fits].IsOpen());
	VHAL_CHECK(!listener.connections[tooLarge].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), packet256))));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A subscriber whose write fails is closed, and only it: the next subscriber still gets the whole message (MQTT 4.8: the errors of one client
// are its own).
static void TestSubscriberWriteFailureClosesOnlyThatSubscriber() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t first = ConnectClient(listener, "first");
	std::size_t second = ConnectClient(listener, "second");
	std::size_t third = ConnectClient(listener, "third");
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, first, Subscribe(1U, { "w" }));
	Queue(listener, second, Subscribe(1U, { "w" }));
	Queue(listener, third, Subscribe(1U, { "w" }));
	Serve(broker);

	listener.connections[second].FailWrite(ResultStatus::timeout);
	Queue(listener, publisher, PublishBytes(0x00U, "w", 0U, "x"));
	Serve(broker);

	const std::vector<uint8> routed = PublishBytes(0x00U, "w", 0U, "x");
	VHAL_CHECK(!listener.connections[second].IsOpen());
	VHAL_CHECK(listener.connections[first].IsOpen());
	VHAL_CHECK(SameBytes(std::span<const uint8>(listener.connections[first].written).last(routed.size()), routed));
	VHAL_CHECK(SameBytes(std::span<const uint8>(listener.connections[third].written).last(routed.size()), routed));
	VHAL_CHECK(listener.connections[publisher].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByTransportError, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 2U);
}


// The publisher is closed by its own message (its write of the routed head fails). The rest of the routing reads the payload from the
// publisher's receive buffer, which is still held, so the other subscriber gets the exact payload. The handler sees the message before it is
// routed, so it gets the same payload too.
static void TestPublisherClosedAsSubscriberOfItsOwnMessageRoutesTheRest() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage);

	std::size_t publisher = ConnectClient(listener, "pub");
	std::size_t other = ConnectClient(listener, "other");
	Queue(listener, publisher, Subscribe(1U, { "#" }));
	Queue(listener, other, Subscribe(1U, { "#" }));
	Serve(broker);

	listener.connections[publisher].FailWrite(ResultStatus::timeout);
	handlerCalls = 0U;
	Queue(listener, publisher, PublishBytes(0x00U, "m", 0U, "abc"));
	Serve(broker);

	const std::vector<uint8> routed = PublishBytes(0x00U, "m", 0U, "abc");
	VHAL_CHECK(!listener.connections[publisher].IsOpen());
	VHAL_CHECK(SameBytes(std::span<const uint8>(listener.connections[other].written).last(routed.size()), routed));
	VHAL_CHECK_EQ(handlerCalls, 1U);
	VHAL_CHECK(recordedPayload == "abc");
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 1U);
}


// Closing a slot frees its entries: a client that closes with two entries leaves the pool empty, so the next client gets both of its filters.
static void TestEntriesAreFreedWhenTheSlotCloses() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	PoolBroker broker(listener);

	std::size_t first = ConnectClient(listener, "first");
	Queue(listener, first, Subscribe(1U, { "a", "b" }));
	Serve(broker);
	listener.connections[first].CloseFromPeer();
	Serve(broker);
	VHAL_CHECK(!listener.connections[first].IsOpen());

	std::size_t second = ConnectClient(listener, "second");
	Queue(listener, second, Subscribe(2U, { "c", "d" }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[second].written, Concat(ConnackAccepted(), Suback(2U, { 0x00U, 0x00U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByPeer, 1U);
}


// The handler sees a client's PUBLISH with its topic, payload, QoS, RETAIN and the publisher's identifier.
static void TestMessageHandlerSeesTheFields() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);
	broker.SetMessageHandler(&RecordMessage);

	std::size_t publisher = ConnectClient(listener, "pub");
	handlerCalls = 0U;
	Queue(listener, publisher, PublishBytes(0x03U, "h/t", 5U, "p1"));
	Serve(broker);

	VHAL_CHECK_EQ(handlerCalls, 1U);
	VHAL_CHECK(recordedTopic == "h/t");
	VHAL_CHECK(recordedPayload == "p1");
	VHAL_CHECK(recordedIdentifier == "pub");
	VHAL_CHECK(recordedRetain);
	VHAL_CHECK(recordedQuality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Puback(5U))));
}


// The application's Publish reaches the matching clients at QoS 0. A topic that is not a Topic Name is refused, and so is a message too large
// for the packet.
static void TestApplicationPublishRoutesAtQualityZeroAndChecksTheTopic() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { "app/#" }));
	Serve(broker);

	VHAL_CHECK(broker.Publish("app/x", AsBytes("hi")) == ResultStatus::ok);
	VHAL_CHECK(broker.Publish("bad/+", AsBytes("hi")) == ResultStatus::invalidData);
	VHAL_CHECK(broker.Publish("", AsBytes("hi")) == ResultStatus::invalidData);

	const std::vector<uint8> payload251(251U, 0x41U);
	std::span<const uint8> tooLarge(payload251.data(), payload251.size());
	VHAL_CHECK(broker.Publish("t", tooLarge) == ResultStatus::outOfRange);

	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), PublishBytes(0x00U, "app/x", 0U, "hi")))));
}


// A handler may call Publish: the message goes out to the matching clients, and the handler gets the result.
static void TestHandlerMayCallPublish() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);
	handlerBroker = &broker;
	broker.SetMessageHandler(&ReplyToMessage);

	std::size_t echo = ConnectClient(listener, "echo");
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, echo, Subscribe(1U, { "echo" }));
	Serve(broker);
	handlerPublishResult = ResultStatus::busy;
	Queue(listener, publisher, PublishBytes(0x00U, "h", 0U, "ping"));
	Serve(broker);

	VHAL_CHECK(handlerPublishResult == ResultStatus::ok);
	VHAL_CHECK(SameBytes(listener.connections[echo].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), PublishBytes(0x00U, "echo", 0U, "pong")))));
	VHAL_CHECK(listener.connections[publisher].IsOpen());
	broker.SetMessageHandler(nullptr);
}


// A handler that calls Poll or Close gets busy, and nothing is closed by the call.
static void TestHandlerThatPollsOrClosesGetsBusy() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);
	handlerBroker = &broker;
	broker.SetMessageHandler(&TryReentering);

	std::size_t publisher = ConnectClient(listener, "pub");
	handlerPollResult = ResultStatus::ok;
	handlerCloseResult = ResultStatus::ok;
	Queue(listener, publisher, PublishBytes(0x00U, "x", 0U, "y"));
	Serve(broker);

	VHAL_CHECK(handlerPollResult == ResultStatus::busy);
	VHAL_CHECK(handlerCloseResult == ResultStatus::busy);
	VHAL_CHECK(listener.connections[publisher].IsOpen());
	VHAL_CHECK_EQ(listener.closeCount, 0);
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);

	// After the handler, Close works again.
	broker.SetMessageHandler(nullptr);
	VHAL_CHECK(broker.Close() == ResultStatus::ok);
	VHAL_CHECK(!listener.connections[publisher].IsOpen());
}


// The counts of the messages, the subscribe refusals and the QoS 2 closes, over one run.
static void TestStatisticsCountTheRoutes() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	RouteBroker broker(listener);

	std::size_t first = ConnectClient(listener, "first");
	std::size_t second = ConnectClient(listener, "second");
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, first, Subscribe(1U, { "s", "a/#/b" }));
	Queue(listener, second, Subscribe(1U, { "s" }));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x00U, "s", 0U, "1"));
	Queue(listener, publisher, PublishBytes(0x04U, "s", 2U, "2"));
	Serve(broker);

	const RouteBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.accepted, 3U);
	VHAL_CHECK_EQ(statistics.subscribeRefusals, 1U);
	VHAL_CHECK_EQ(statistics.messagesReceived, 1U);
	VHAL_CHECK_EQ(statistics.messagesDelivered, 2U);
	VHAL_CHECK_EQ(statistics.closedByQualityOfServiceTwo, 1U);
	VHAL_CHECK_EQ(statistics.closedByProtocolError, 0U);
}


// A broker with no subscriptions refuses every filter, routes nothing, and still runs the application's Publish with no subscriber.
static void TestZeroSubscriptionsRefuseEveryFilter() {
	routeNowMs = 0U;
	RouteListener listener;
	AttachClock(listener);
	NoPoolBroker broker(listener);

	std::size_t client = ConnectClient(listener, "a");
	Queue(listener, client, Subscribe(3U, { "a", "b/c" }));
	Queue(listener, client, PublishBytes(0x00U, "a", 0U, "x"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[client].written, Concat(ConnackAccepted(), Suback(3U, { 0x80U, 0x80U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().subscribeRefusals, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 0U);
	VHAL_CHECK(broker.Publish("a", AsBytes("x")) == ResultStatus::ok);
}


int main() {
	TestSubscribeReturnCodesFollowTheFilters();
	TestFullPoolRefusesWithFailure();
	TestSameFilterIsReplacedNotAdded();
	TestUnsubscribeAnswersEveryRequest();
	TestOverlappingSubscribersGetOneCopyEach();
	TestPublisherSubscribedToItsOwnTopicGetsItsMessage();
	TestDollarTopicIsNotMatchedByHash();
	TestForwardedMessageHasRetainZeroAndIsNotStored();
	TestQualityOneIsAcknowledgedAndRoutedAtQualityZero();
	TestQualityTwoClosesTheConnection();
	TestInvalidTopicNameClosesTheConnection();
	TestLargestPayloadThatFitsIsRouted();
	TestSubscriberWriteFailureClosesOnlyThatSubscriber();
	TestPublisherClosedAsSubscriberOfItsOwnMessageRoutesTheRest();
	TestEntriesAreFreedWhenTheSlotCloses();
	TestMessageHandlerSeesTheFields();
	TestApplicationPublishRoutesAtQualityZeroAndChecksTheTopic();
	TestHandlerMayCallPublish();
	TestHandlerThatPollsOrClosesGetsBusy();
	TestStatisticsCountTheRoutes();
	TestZeroSubscriptionsRefuseEveryFilter();
	return VhalCheck::Finish("TestBrokerRoute");
}
