// The outbound QoS 1 module of the MQTT broker over FakeListener and a fake clock (MQTT 3.1.1 sections 2.3.1, 3.3.5, 3.8.4, 3.9.3, 4.3.2, 4.4 and
// 4.8): the grant of each SUBSCRIBE filter in its SUBACK, a message at the lower of its QoS and the grant, one copy at the highest grant of the
// matching entries, the PUBACK that frees an identifier, the PUBACK that closes, a full window that skips only its own subscriber, the identifiers
// that skip one in flight across the wrap, a close that clears the table, the retained message and the will at QoS 1, the application's Publish
// with its cap, and a broker without the module, with its size.
#include "FakeListener.h"
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Broker.h>
#include <Protocols/Network/Mqtt/BrokerBuilder.h>
#include <Protocols/Network/Mqtt/MemoryRetainedStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>


static uint32 qosNowMs = 0U;


static uint32 QosNowMs() {
	return qosNowMs;
}


// The listener of every broker here: four connections, which the test offers one at a time, in the order of the calls to Offer.
using QosListener = FakeListener<4U>;


// A broker with the QoS 1 module, a window of two messages for each client, retained messages, and wills. Eight subscriptions of 32 bytes.
using QosBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<QosListener>()
		.Clock<&QosNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Retained<Mqtt::MemoryRetainedStore<8U, 32U, 64U>>()
		.Will(32U, 64U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 2U);
}>;


// A broker with the module off, as the default builds it. Its size is the tripwire of TestBrokerRetained.cpp, since it has the same parts.
using OffBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder().Listener<QosListener>().Clock<&QosNowMs>().QualityOfService(Mqtt::QualityOfService::AtMostOnce);
}>;


// The module off costs nothing: the broker is the size of TestBrokerRetained.cpp (3232 bytes on a 64-bit host), and the module on adds to it.
static_assert(sizeof(void*) != 8U || sizeof(OffBroker) == 3232U, "MQTT: a broker without the QoS 1 module must keep its size of 3232 bytes");
static_assert(sizeof(void*) != 8U || sizeof(QosBroker) > sizeof(OffBroker), "MQTT: a broker with the QoS 1 module must hold its windows");


// Every transport of the listener reads the fake clock.
static void AttachClock(QosListener& listener) {
	listener.clockMs = &qosNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &qosNowMs;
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


// True when the bytes end with the expected bytes, which is how a PUBLISH that is written last is checked.
static bool EndsWith(std::span<const uint8> actual, std::span<const uint8> expected) {
	if (actual.size() < expected.size()) {
		return false;
	}

	return SameBytes(actual.last(expected.size()), expected);
}


static std::span<const uint8> AsBytes(std::string_view text) {
	return std::span<const uint8>(reinterpret_cast<const uint8*>(text.data()), text.size());
}


// One filter of a SUBSCRIBE with the Requested QoS it asks for (MQTT 3.1.1 section 3.8.3).
struct SubscribeRequest {
	std::string_view filter;
	uint8 quality;
};


// A CONNECT with Clean Session 1 and a Keep Alive of 60 seconds, for the identifier given (MQTT 3.1.1 section 3.1).
static std::vector<uint8> Connect(std::string_view identifier) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// A CONNECT with Clean Session 1 and a will at QoS 1 on the topic and with the payload given (MQTT 3.1.1 sections 3.1.2.5 and 3.1.3).
static std::vector<uint8> ConnectWithQualityOneWill(std::string_view identifier, std::string_view willTopic, std::string_view willPayload) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x0EU, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
	body.insert(body.end(), identifier.begin(), identifier.end());
	body.push_back(static_cast<uint8>(willTopic.size() >> 8U));
	body.push_back(static_cast<uint8>(willTopic.size() & 0xFFU));
	body.insert(body.end(), willTopic.begin(), willTopic.end());
	body.push_back(static_cast<uint8>(willPayload.size() >> 8U));
	body.push_back(static_cast<uint8>(willPayload.size() & 0xFFU));
	body.insert(body.end(), willPayload.begin(), willPayload.end());
	return Concat(Bytes({ 0x10U, static_cast<uint8>(body.size()) }), body);
}


// CONNACK 0x00 with Session Present 0.
static std::vector<uint8> ConnackAccepted() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// A SUBSCRIBE of the filters, each with its Requested QoS (MQTT 3.1.1 section 3.8).
static std::vector<uint8> Subscribe(uint16 identifier, std::initializer_list<SubscribeRequest> requests) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	for (const SubscribeRequest& request : requests) {
		body.push_back(static_cast<uint8>(request.filter.size() >> 8U));
		body.push_back(static_cast<uint8>(request.filter.size() & 0xFFU));
		body.insert(body.end(), request.filter.begin(), request.filter.end());
		body.push_back(request.quality);
	}

	return Concat(Bytes({ 0x82U, static_cast<uint8>(body.size()) }), body);
}


// A SUBACK with the packet identifier and the return codes (MQTT 3.1.1 section 3.9).
static std::vector<uint8> Suback(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> body = Bytes({ static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
	body.insert(body.end(), codes.begin(), codes.end());
	return Concat(Bytes({ 0x90U, static_cast<uint8>(body.size()) }), body);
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


// The options of a Publish at the QoS given, without RETAIN.
static Mqtt::PublishOptions AtQuality(Mqtt::QualityOfService quality) {
	return Mqtt::PublishOptions{ quality, false };
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out.
static std::size_t ConnectClient(QosListener& listener, std::string_view identifier) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(Connect(identifier));
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(QosListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled, with the idle wait of the broker moving the fake clock.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// One pass of the broker, which handles the queued bytes without waiting. It is used where a test sends a great many packets.
template <typename BrokerType>
static void ServeOnce(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(0U), ResultStatus::ok);
}


// The subscriber gets the message at QoS 1 with the identifier of its slot, and the PUBACK of the subscriber frees that identifier.
static void TestQualityOneMessageToQualityOneSubscriberCarriesAnIdentifier() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x01U }), PublishBytes(0x02U, "q", 1U, "p")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityOne, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 1U);

	Queue(listener, subscriber, Puback(1U));
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetStatistics().acknowledgementsReceived, 1U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
}


// An inbound QoS 1 PUBLISH is acknowledged to its publisher, and it is routed to a QoS 1 subscriber at QoS 1 with the broker's identifier.
static void TestInboundQualityOneIsRoutedAtQualityOne() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x02U, "q", 9U, "pl"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Puback(9U))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x01U }), PublishBytes(0x02U, "q", 1U, "pl")))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 1U);
}


// A QoS 1 message to a subscriber granted 0 goes at QoS 0, with no identifier taken.
static void TestQualityOneMessageToQualityZeroSubscriberGoesAtQualityZero() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 0U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U }), PublishBytes(0x00U, "q", 0U, "p")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityOne, 0U);
}


// A QoS 0 message to a subscriber granted 1 stays at QoS 0: the grant is a maximum.
static void TestQualityZeroMessageToQualityOneSubscriberStaysAtQualityZero() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p")), ResultStatus::ok);
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x01U }), PublishBytes(0x00U, "q", 0U, "p")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityOne, 0U);
}


// Two filters of one client match the topic, with grants 0 and 1: the client gets one copy, at QoS 1, the highest grant (MQTT-3.3.5-1).
static void TestOverlappingFiltersGetOneCopyAtTheHighestGrant() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 0U }, { "+", 1U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x00U, 0x01U }), PublishBytes(0x02U, "q", 1U, "p")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 1U);
}


// The SUBACK grants the lower of the Requested QoS and the built QoS: 1 for a request of 1, 1 for a request of 2, and 0 for a request of 0 (MQTT
// 3.8.4 and 3.9.3). A filter that is replaced takes the grant of the new SUBSCRIBE (MQTT-3.8.4-3).
static void TestSubscribeGrantsTheLowerOfRequestAndBuiltQuality() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(3U, { { "a/#", 1U }, { "b", 2U }, { "c", 0U } }));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Suback(3U, { 0x01U, 0x01U, 0x00U }))));

	Queue(listener, subscriber, Subscribe(4U, { { "c", 1U } }));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(Concat(ConnackAccepted(), Suback(3U, { 0x01U, 0x01U, 0x00U })), Suback(4U, { 0x01U }))));

	VHAL_CHECK_EQ(broker.Publish("c", AsBytes("p"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x02U, "c", 1U, "p")));
}


// With the module off, every grant is QoS 0, and a PUBLISH at QoS 1 from a client is acknowledged and routed at QoS 0, as before.
static void TestWithoutTheModuleEveryGrantIsQualityZero() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	OffBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Suback(1U, { 0x00U }))));
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p")), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x00U, "q", 0U, "p")));
}


// A PUBACK frees its identifier, so the window has room again: the third message waits for the first PUBACK, and the fourth takes identifier 3.
static void TestPubackFreesTheIdentifierAndTheWindow() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);

	const Mqtt::PublishOptions quality = AtQuality(Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("a"), quality), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("b"), quality), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("c"), quality), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 1U);

	Queue(listener, subscriber, Puback(1U));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("d"), quality), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x02U, "q", 3U, "d")));
	VHAL_CHECK_EQ(broker.GetStatistics().acknowledgementsReceived, 1U);
}


// A PUBACK for an identifier that is not in flight closes the connection as a protocol error (MQTT-4.8.0-1), and the others stay connected.
static void TestUnknownPubackClosesTheConnection() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);
	std::size_t other = ConnectClient(listener, "other");
	Queue(listener, other, Subscribe(2U, { { "x", 0U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);

	Queue(listener, subscriber, Puback(7U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[subscriber].IsOpen());
	VHAL_CHECK(listener.connections[other].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
}


// A full window does not send the message to its subscriber, and counts it. The other subscriber, granted 0, still gets all three messages.
static void TestFullWindowSkipsOnlyTheFullSubscriber() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t full = ConnectClient(listener, "a");
	std::size_t other = ConnectClient(listener, "b");
	Queue(listener, full, Subscribe(1U, { { "q", 1U } }));
	Queue(listener, other, Subscribe(2U, { { "q", 0U } }));
	Serve(broker);

	const Mqtt::PublishOptions quality = AtQuality(Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);

	const std::vector<uint8> fullExpected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x01U }), Concat(PublishBytes(0x02U, "q", 1U, "p"),
		PublishBytes(0x02U, "q", 2U, "p"))));
	VHAL_CHECK(SameBytes(listener.connections[full].written, fullExpected));

	const std::vector<uint8> otherExpected = Concat(ConnackAccepted(), Concat(Suback(2U, { 0x00U }), Concat(PublishBytes(0x00U, "q", 0U, "p"),
		Concat(PublishBytes(0x00U, "q", 0U, "p"), PublishBytes(0x00U, "q", 0U, "p")))));
	VHAL_CHECK(SameBytes(listener.connections[other].written, otherExpected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityOne, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 5U);
}


// The identifiers of a slot start at 1, go up to 65535 and wrap to 1, and skip 0 and the identifiers in flight. Identifier 1 stays in flight, so
// after the wrap the next message skips it and takes 2, which its PUBACK has freed.
static void TestIdentifiersSkipTheOnesInFlightAcrossTheWrap() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);

	const Mqtt::PublishOptions quality = AtQuality(Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);
	for (uint32 sent = 2U; sent <= 65535U; sent++) {
		VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);
		Queue(listener, subscriber, Puback(static_cast<uint16>(sent)));
		ServeOnce(broker);
	}

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x02U, "q", 2U, "p")));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().acknowledgementsReceived, 65534U);
}


// A close clears the slot's table: a subscriber that closes with two messages in flight leaves no identifiers behind, and the next client in
// the slot starts at identifier 1 with a window of its own.
static void TestCloseClearsTheSlotsTable() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t first = ConnectClient(listener, "first");
	Queue(listener, first, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);
	const Mqtt::PublishOptions quality = AtQuality(Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);

	listener.connections[first].CloseFromPeer();
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByPeer, 1U);

	std::size_t second = ConnectClient(listener, "second");
	Queue(listener, second, Subscribe(2U, { { "q", 1U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), quality), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[second].written, PublishBytes(0x02U, "q", 1U, "p")));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 0U);
}


// A retained QoS 1 message is sent after the SUBACK at QoS 1 with RETAIN 1, since it is stored at QoS 1 and the filter is granted 1 (MQTT-3.3.1-6
// and MQTT-3.3.1-8). A subscriber granted 0 gets the same message at QoS 0.
static void TestRetainedQualityOneMessageIsSentAtQualityOne() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	Mqtt::PublishOptions retained;
	retained.quality = Mqtt::QualityOfService::AtLeastOnce;
	retained.retain = true;
	VHAL_CHECK_EQ(broker.Publish("r", AsBytes("v"), retained), ResultStatus::ok);

	std::size_t granted = ConnectClient(listener, "granted");
	Queue(listener, granted, Subscribe(1U, { { "r", 1U } }));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[granted].written, Concat(ConnackAccepted(), Concat(Suback(1U, { 0x01U }), PublishBytes(0x03U, "r", 1U, "v")))));

	std::size_t downgraded = ConnectClient(listener, "downgraded");
	Queue(listener, downgraded, Subscribe(2U, { { "r", 0U } }));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[downgraded].written, Concat(ConnackAccepted(), Concat(Suback(2U, { 0x00U }), PublishBytes(0x01U, "r", 0U, "v")))));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityOne, 1U);
}


// A will at QoS 1 is routed at QoS 1 to a subscriber granted 1, when the connection closes with no DISCONNECT (MQTT-3.1.2-8).
static void TestWillAtQualityOneIsRoutedAtQualityOne() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "w", 1U } }));
	Serve(broker);

	std::size_t client = listener.offeredCount;
	listener.Offer();
	listener.connections[client].Queue(ConnectWithQualityOneWill("will", "w", "bye"));
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetClientCount(), 2U);

	listener.connections[client].CloseFromPeer();
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x02U, "w", 1U, "bye")));
}


// The application's Publish is capped by the built QoS: a QoS 1 message on the QoS 1 broker is sent, and a quality above it is refused with
// notSupported, and nothing is sent. The broker without the module refuses QoS 1 the same way.
static void TestApplicationPublishIsCappedByTheBuiltQuality() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	QosBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);
	const std::vector<uint8> before = listener.connections[subscriber].written;

	const Mqtt::QualityOfService exactlyOnce = static_cast<Mqtt::QualityOfService>(2U);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(exactlyOnce)), ResultStatus::notSupported);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, before));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 0U);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x02U, "q", 1U, "p")));

	qosNowMs = 0U;
	QosListener offListener;
	AttachClock(offListener);
	OffBroker offBroker(offListener);
	VHAL_CHECK_EQ(offBroker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::notSupported);
}


// With the module off, a PUBACK from a client still closes the connection, as a protocol error (MQTT-4.8.0-1).
static void TestWithoutTheModulePubackStillCloses() {
	qosNowMs = 0U;
	QosListener listener;
	AttachClock(listener);
	OffBroker broker(listener);

	std::size_t client = ConnectClient(listener, "client");
	Serve(broker);
	Queue(listener, client, Puback(1U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[client].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
}


int main() {
	TestQualityOneMessageToQualityOneSubscriberCarriesAnIdentifier();
	TestInboundQualityOneIsRoutedAtQualityOne();
	TestQualityOneMessageToQualityZeroSubscriberGoesAtQualityZero();
	TestQualityZeroMessageToQualityOneSubscriberStaysAtQualityZero();
	TestOverlappingFiltersGetOneCopyAtTheHighestGrant();
	TestSubscribeGrantsTheLowerOfRequestAndBuiltQuality();
	TestWithoutTheModuleEveryGrantIsQualityZero();
	TestPubackFreesTheIdentifierAndTheWindow();
	TestUnknownPubackClosesTheConnection();
	TestFullWindowSkipsOnlyTheFullSubscriber();
	TestIdentifiersSkipTheOnesInFlightAcrossTheWrap();
	TestCloseClearsTheSlotsTable();
	TestRetainedQualityOneMessageIsSentAtQualityOne();
	TestWillAtQualityOneIsRoutedAtQualityOne();
	TestApplicationPublishIsCappedByTheBuiltQuality();
	TestWithoutTheModulePubackStillCloses();
	return VhalCheck::Finish("TestBrokerQualityOfService");
}
