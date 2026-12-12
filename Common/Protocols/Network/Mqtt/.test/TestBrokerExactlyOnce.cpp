// The QoS 2 module of the MQTT broker over FakeListener and a fake clock (MQTT 3.1.1 sections 2.3.1, 3.3.5, 3.6, 3.7, 3.8.4, 3.9.3, 4.3.3, 4.4 and
// 4.8): an inbound PUBLISH routed once and answered with PUBREC, a resend before its PUBREL that is answered and not routed, a PUBREL that is answered
// with PUBCOMP and frees its identifier, a PUBREL for an unknown identifier, a full inbound table that closes the connection, the outbound flow to a
// subscriber granted 2 with its PUBREL and PUBCOMP, a subscriber granted 1 that gets the message at QoS 1, the five protocol errors of the outbound
// flow, a window that mixes QoS 1 and QoS 2 entries, a retained and a will message at QoS 2, a refused publish that is answered and not routed, a
// close that clears both tables, the statistics, and the sizes of the broker with and without the modules.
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
#include <vector>


static uint32 exactlyNowMs = 0U;


static uint32 ExactlyNowMs() {
	return exactlyNowMs;
}


// The listener of every broker here: four connections, which the test offers one at a time, in the order of the calls to Offer.
using ExactlyListener = FakeListener<4U>;


// A broker with the QoS 2 module, a window of two messages for each client, retained messages, and wills. Eight subscriptions of 32 bytes.
using ExactlyBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<ExactlyListener>()
		.Clock<&ExactlyNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Retained<Mqtt::MemoryRetainedStore<8U, 32U, 64U>>()
		.Will(32U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U);
}>;


// A broker with the QoS 1 module and the same parts as ExactlyBroker, which is the QoS 1 broker of TestBrokerQualityOfService.cpp.
using AtLeastOnceBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<ExactlyListener>()
		.Clock<&ExactlyNowMs>()
		.MaxClients(4U)
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.Retained<Mqtt::MemoryRetainedStore<8U, 32U, 64U>>()
		.Will(32U, 64U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 2U);
}>;


// A broker with the QoS 2 module and a refusing authorizer: it refuses the topic "denied" and allows everything else (MQTT 3.1.1 section 3.3.5).
class RefusingAuthorizer {
public:
	bool MayPublish(std::string_view, std::string_view topic) {
		return topic != "denied";
	}


	bool MaySubscribe(std::string_view, std::string_view) {
		return true;
	}
};


using AuthorizedBroker = Mqtt::Broker<+[] {
	return Mqtt::BrokerBuilder()
		.Listener<ExactlyListener>()
		.Clock<&ExactlyNowMs>()
		.Subscriptions(8U, 32U)
		.IdleWait(1U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U)
		.Authorizer<RefusingAuthorizer>();
}>;


// The sizes, measured on a 64-bit host with GCC 15 (the QoS 2 broker is 16 bytes larger than the QoS 1 one, which is the inbound table of four slots
// of two identifiers). The broker with the QoS 1 module is the size that TestBrokerQualityOfService.cpp has in its build, and it does not change.
static_assert(sizeof(void*) != 8U || sizeof(AtLeastOnceBroker) == 3864U, "MQTT: a broker with the QoS 1 module must keep its size of 3864 bytes");
static_assert(sizeof(void*) != 8U || sizeof(ExactlyBroker) == 3880U, "MQTT: a broker with the QoS 2 module must be 3880 bytes");
static_assert(sizeof(void*) != 8U || sizeof(ExactlyBroker) >= sizeof(AtLeastOnceBroker) + 4U * 2U * sizeof(uint16),
	"MQTT: the QoS 2 module must cost at least the inbound table of four slots of two identifiers");
static_assert(sizeof(void*) != 8U || sizeof(AtLeastOnceBroker::Statistics) == 21U * sizeof(uint32),
	"MQTT: a broker with the QoS 1 module has the counts of the QoS 1 module, and no QoS 2 counts");
static_assert(sizeof(void*) != 8U || sizeof(ExactlyBroker::Statistics) == 26U * sizeof(uint32),
	"MQTT: a broker with the QoS 2 module has the five counts of the QoS 2 module more than the QoS 1 broker");


// Every transport of the listener reads the fake clock.
static void AttachClock(ExactlyListener& listener) {
	listener.clockMs = &exactlyNowMs;
	for (FakeTransport& transport : listener.connections) {
		transport.clockMs = &exactlyNowMs;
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


// A CONNECT with a will on the topic and with the payload given, and with the connect flags given: Clean Session 1 and the Will Flag, with the will's
// QoS in bits 3 and 4 (MQTT 3.1.1 sections 3.1.2.5 and 3.1.3). 0x0E is a will at QoS 1, and 0x16 is a will at QoS 2.
static std::vector<uint8> ConnectWithWill(std::string_view identifier, std::string_view willTopic, std::string_view willPayload, uint8 connectFlags) {
	std::vector<uint8> body = Bytes({ 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, connectFlags, 0x00U, 0x3CU, 0x00U, static_cast<uint8>(identifier.size()) });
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


// A PUBLISH with the flags given (QoS and RETAIN, with DUP in bit 3), the topic, the packet identifier when the QoS is above 0, and the payload
// (section 3.3).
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


// A PUBACK with the packet identifier (MQTT 3.1.1 section 3.4).
static std::vector<uint8> Puback(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A PUBREC with the packet identifier (MQTT 3.1.1 section 3.5).
static std::vector<uint8> Pubrec(uint16 identifier) {
	return Bytes({ 0x50U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A PUBREL with the packet identifier. Its flags are 0010 (MQTT 3.1.1 section 3.6.1).
static std::vector<uint8> Pubrel(uint16 identifier) {
	return Bytes({ 0x62U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// A PUBCOMP with the packet identifier (MQTT 3.1.1 section 3.7).
static std::vector<uint8> Pubcomp(uint16 identifier) {
	return Bytes({ 0x70U, 0x02U, static_cast<uint8>(identifier >> 8U), static_cast<uint8>(identifier & 0xFFU) });
}


// The options of a Publish at the QoS given, without RETAIN.
static Mqtt::PublishOptions AtQuality(Mqtt::QualityOfService quality) {
	return Mqtt::PublishOptions{ quality, false };
}


// Queues the CONNECT of a client. Its connection is the next one that the listener hands out.
static std::size_t ConnectClient(ExactlyListener& listener, std::string_view identifier) {
	std::size_t index = listener.offeredCount;
	listener.Offer();
	listener.connections[index].Queue(Connect(identifier));
	return index;
}


// Queues bytes on the connection of a client.
static void Queue(ExactlyListener& listener, std::size_t index, const std::vector<uint8>& bytes) {
	listener.connections[index].Queue(bytes);
}


// Serves the broker until the queued bytes are handled, with the idle wait of the broker moving the fake clock.
template <typename BrokerType>
static void Serve(BrokerType& broker) {
	VHAL_CHECK_EQ(broker.Poll(50U), ResultStatus::ok);
}


// A QoS 2 PUBLISH of a publisher on topic "q", with the identifier and the payload given (section 3.3).
static void PublishQualityTwo(ExactlyListener& listener, std::size_t publisher, uint16 identifier, std::string_view payload) {
	Queue(listener, publisher, PublishBytes(0x04U, "q", identifier, payload));
}


// A QoS 2 PUBLISH from a client is routed once to a subscriber granted 2, with the broker's identifier, and the publisher gets its PUBREC with the
// identifier it sent (MQTT-4.3.3-2, section 3.5).
static void TestInboundQualityTwoIsRoutedOnceAndAcknowledged() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	PublishQualityTwo(listener, publisher, 9U, "pl");
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Pubrec(9U))));
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }), PublishBytes(0x04U, "q", 1U, "pl")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesAcceptedAtQualityTwo, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityTwo, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByQualityOfServiceTwo, 0U);
}


// A PUBLISH with an identifier that the inbound table holds is a resend. It is answered with PUBREC again, and it is not routed (MQTT-4.3.3-2). The
// DUP flag does not decide this: the identifier does.
static void TestResendBeforePubrelIsNotRoutedAndGetsPubrecAgain() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	PublishQualityTwo(listener, publisher, 9U, "pl");
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x0CU, "q", 9U, "pl"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Concat(Pubrec(9U), Pubrec(9U)))));
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }), PublishBytes(0x04U, "q", 1U, "pl")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesAcceptedAtQualityTwo, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().duplicatesNotRouted, 1U);
}


// A PUBREL answers with PUBCOMP with the same identifier, and frees the identifier. The same identifier that comes after the PUBCOMP is a new
// message, and it is routed again (MQTT-4.3.3-2).
static void TestPubrelFreesTheIdentifierAndTheSameIdentifierIsNewAgain() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x04U, "q", 9U, "a"));
	Serve(broker);
	Queue(listener, publisher, Pubrel(9U));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x04U, "q", 9U, "b"));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Concat(Pubrec(9U), Concat(Pubcomp(9U), Pubrec(9U))))));
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }),
		Concat(PublishBytes(0x04U, "q", 1U, "a"), PublishBytes(0x04U, "q", 2U, "b"))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesAcceptedAtQualityTwo, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().duplicatesNotRouted, 0U);
}


// A PUBREL for an identifier that the inbound table does not hold still gets its PUBCOMP, and the connection stays open (MQTT-4.3.3-2).
static void TestPubrelForAnUnknownIdentifierGetsPubcomp() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Serve(broker);
	Queue(listener, publisher, Pubrel(77U));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Pubcomp(77U))));
	VHAL_CHECK(listener.connections[publisher].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 0U);
}


// The inbound table has inFlightPerClient entries, two here. A third identifier that waits for its PUBREL closes the connection, before anything is
// routed or answered, and the close is counted in closedByInboundFull. The table bounds the messages that wait, since section 3.1.1 has no receive maximum.
static void TestFullInboundTableClosesTheConnection() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t publisher = ConnectClient(listener, "pub");
	Serve(broker);
	PublishQualityTwo(listener, publisher, 1U, "a");
	Serve(broker);
	PublishQualityTwo(listener, publisher, 2U, "b");
	Serve(broker);
	PublishQualityTwo(listener, publisher, 3U, "c");
	Serve(broker);

	VHAL_CHECK(!listener.connections[publisher].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Concat(Pubrec(1U), Pubrec(2U)))));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByInboundFull, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 2U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
}


// The outbound flow to a subscriber granted 2 (section 4.3.3, MQTT-4.3.3-1): the PUBLISH with the broker's identifier, the PUBREC, which gets a PUBREL
// with the same identifier, and the PUBCOMP, which frees the entry. The identifier is not reused at once: the next message takes the next one.
static void TestOutboundFlowToSubscriberGrantedTwo() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	const std::vector<uint8> published = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }), PublishBytes(0x04U, "q", 1U, "p")));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, published));

	Queue(listener, subscriber, Pubrec(1U));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(published, Pubrel(1U))));

	Queue(listener, subscriber, Pubcomp(1U));
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetStatistics().pubcompsReceived, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityTwo, 1U);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p2"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x04U, "q", 2U, "p2")));
	VHAL_CHECK_EQ(broker.GetClientCount(), 1U);
}


// A message at QoS 2 to a subscriber granted 1 goes out at QoS 1: the grant is the maximum (MQTT-3.8.4-6). Its PUBACK frees the entry, and no
// PUBREL is sent.
static void TestQualityTwoMessageToQualityOneSubscriberGoesAtQualityOne() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x02U, "q", 1U, "p")));

	Queue(listener, subscriber, Puback(1U));
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityOne, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityTwo, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().acknowledgementsReceived, 1U);
	VHAL_CHECK(listener.connections[subscriber].IsOpen());
}


// A PUBREC for an identifier that is not in flight closes the subscriber's connection (MQTT-4.8.0-1), and nothing else is sent to it.
static void TestPubrecForAnUnknownIdentifierCloses() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	Queue(listener, subscriber, Pubrec(5U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[subscriber].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Suback(1U, { 0x02U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);
}


// A PUBREC for a QoS 1 entry closes the connection: a QoS 1 entry waits for its PUBACK, not for a PUBREC (MQTT-4.8.0-1).
static void TestPubrecForAQualityOneEntryCloses() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 1U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	Queue(listener, subscriber, Pubrec(1U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[subscriber].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written,
		Concat(ConnackAccepted(), Concat(Suback(1U, { 0x01U }), PublishBytes(0x02U, "q", 1U, "p")))));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A second PUBREC for an entry that already has its PUBREL closes the connection: the entry is awaitingComplete, so no PUBREC is due (MQTT-4.8.0-1).
static void TestSecondPubrecCloses() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	Queue(listener, subscriber, Pubrec(1U));
	Serve(broker);
	Queue(listener, subscriber, Pubrec(1U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[subscriber].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written,
		Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }), Concat(PublishBytes(0x04U, "q", 1U, "p"), Pubrel(1U))))));
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A PUBCOMP before the PUBREC of its entry closes the connection: the entry is awaitingReceived (MQTT-4.8.0-1). A PUBCOMP for an identifier that is not
// in flight closes it too.
static void TestPubcompBeforePubrecCloses() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	Queue(listener, subscriber, Pubcomp(1U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[subscriber].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written,
		Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }), PublishBytes(0x04U, "q", 1U, "p")))));
	VHAL_CHECK_EQ(broker.GetStatistics().pubcompsReceived, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A PUBCOMP for an identifier that is not in flight closes the connection too (MQTT-4.8.0-1).
static void TestPubcompForAnUnknownIdentifierCloses() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	Queue(listener, subscriber, Pubcomp(3U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[subscriber].IsOpen());
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// A PUBACK for a QoS 2 entry closes the connection: that entry waits for a PUBREC, and a PUBACK answers only a QoS 1 entry (MQTT-4.8.0-1).
static void TestPubackForAQualityTwoEntryCloses() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	Queue(listener, subscriber, Puback(1U));
	Serve(broker);

	VHAL_CHECK(!listener.connections[subscriber].IsOpen());
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written,
		Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }), PublishBytes(0x04U, "q", 1U, "p")))));
	VHAL_CHECK_EQ(broker.GetStatistics().acknowledgementsReceived, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().closedByProtocolError, 1U);
}


// The window of two holds a QoS 1 entry and a QoS 2 entry together. A third message for the subscriber finds the window full, and it is counted in
// messagesWindowFull. The PUBACK frees the QoS 1 entry, and the PUBREC, PUBREL and PUBCOMP free the QoS 2 entry, after which the next message is sent.
static void TestMixedWindowOfQualityOneAndQualityTwoEntries() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("a"), AtQuality(Mqtt::QualityOfService::AtLeastOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("b"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("c"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 1U);

	Queue(listener, subscriber, Puback(1U));
	Serve(broker);
	Queue(listener, subscriber, Pubrec(2U));
	Serve(broker);
	Queue(listener, subscriber, Pubcomp(2U));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("d"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	const std::vector<uint8> expected = Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }),
		Concat(PublishBytes(0x02U, "q", 1U, "a"), Concat(PublishBytes(0x04U, "q", 2U, "b"), Concat(Pubrel(2U), PublishBytes(0x04U, "q", 3U, "d"))))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, expected));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesWindowFull, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityOne, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityTwo, 2U);
	VHAL_CHECK_EQ(broker.GetStatistics().acknowledgementsReceived, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().pubcompsReceived, 1U);
}


// A retained QoS 2 message is sent after the SUBACK, at QoS 2 with RETAIN 1, since the filter is granted 2 (MQTT-3.3.1-6 and MQTT-3.3.1-8).
static void TestRetainedQualityTwoMessageIsSentAfterSuback() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	Mqtt::PublishOptions retained;
	retained.quality = Mqtt::QualityOfService::ExactlyOnce;
	retained.retain = true;
	VHAL_CHECK_EQ(broker.Publish("r", AsBytes("v"), retained), ResultStatus::ok);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "r", 2U } }));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[subscriber].written,
		Concat(ConnackAccepted(), Concat(Suback(1U, { 0x02U }), PublishBytes(0x05U, "r", 1U, "v")))));
	VHAL_CHECK_EQ(broker.GetStatistics().retainedStored, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().retainedSent, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityTwo, 1U);
}


// A will at QoS 2 is routed at QoS 2 to a subscriber granted 2, when the connection closes with no DISCONNECT (MQTT-3.1.2-8).
static void TestWillAtQualityTwoIsRoutedAtQualityTwo() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "w", 2U } }));
	Serve(broker);

	std::size_t client = listener.offeredCount;
	listener.Offer();
	listener.connections[client].Queue(ConnectWithWill("will", "w", "bye", 0x16U));
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetClientCount(), 2U);

	listener.connections[client].CloseFromPeer();
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetStatistics().willsPublished, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityTwo, 1U);
	VHAL_CHECK(EndsWith(listener.connections[subscriber].written, PublishBytes(0x04U, "w", 1U, "bye")));
}


// The application's Publish at QoS 2 is sent at the lower of QoS 2 and each grant: QoS 2 to the subscriber granted 2, and QoS 0 to the one granted 0.
static void TestApplicationPublishAtQualityTwoIsSentAtEachGrant() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t granted = ConnectClient(listener, "granted");
	Queue(listener, granted, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	std::size_t lowest = ConnectClient(listener, "lowest");
	Queue(listener, lowest, Subscribe(2U, { { "q", 0U } }));
	Serve(broker);

	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[granted].written, PublishBytes(0x04U, "q", 1U, "p")));
	VHAL_CHECK(SameBytes(listener.connections[lowest].written, Concat(ConnackAccepted(), Concat(Suback(2U, { 0x00U }), PublishBytes(0x00U, "q", 0U, "p")))));
	VHAL_CHECK_EQ(broker.GetStatistics().messagesSentAtQualityTwo, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesDelivered, 2U);
}


// A refused PUBLISH at QoS 2 is answered as usual, with PUBREC and then PUBCOMP (MQTT-3.3.5-2), and it is not routed. A resend of it before its PUBREL is
// answered with PUBREC and is not routed either, since its identifier is in the inbound table.
static void TestRefusedPublishAtQualityTwoIsAnsweredAndNotRouted() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	AuthorizedBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "#", 2U } }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x04U, "denied", 9U, "x"));
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x0CU, "denied", 9U, "x"));
	Serve(broker);
	Queue(listener, publisher, Pubrel(9U));
	Serve(broker);

	VHAL_CHECK(SameBytes(listener.connections[publisher].written, Concat(ConnackAccepted(), Concat(Pubrec(9U), Concat(Pubrec(9U), Pubcomp(9U))))));
	VHAL_CHECK(SameBytes(listener.connections[subscriber].written, Concat(ConnackAccepted(), Suback(1U, { 0x02U }))));
	VHAL_CHECK_EQ(broker.GetStatistics().publishPolicyDrops, 1U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesReceived, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesAcceptedAtQualityTwo, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().duplicatesNotRouted, 1U);
	VHAL_CHECK(listener.connections[publisher].IsOpen());
}


// A close clears both tables of its slot. A subscriber that closes with two QoS 2 messages waiting for their PUBRECs leaves no identifiers behind, and
// the next client in the slot starts at identifier 1. A publisher that closes with an identifier waiting for its PUBREL clears it too, so the same
// identifier on its next connection is a new message, and it is routed and answered with PUBREC, not answered as a resend.
static void TestCloseClearsBothTables() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t first = ConnectClient(listener, "first");
	Queue(listener, first, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	listener.connections[first].CloseFromPeer();
	Serve(broker);
	VHAL_CHECK_EQ(broker.GetClientCount(), 0U);

	std::size_t second = ConnectClient(listener, "second");
	Queue(listener, second, Subscribe(2U, { { "q", 2U } }));
	Serve(broker);
	VHAL_CHECK_EQ(broker.Publish("q", AsBytes("p"), AtQuality(Mqtt::QualityOfService::ExactlyOnce)), ResultStatus::ok);
	VHAL_CHECK(EndsWith(listener.connections[second].written, PublishBytes(0x04U, "q", 1U, "p")));

	// The publisher's messages go to topic "in", which no subscriber holds, so the subscriber's window is not touched by them.
	std::size_t publisher = ConnectClient(listener, "pub");
	Queue(listener, publisher, PublishBytes(0x04U, "in", 9U, "x"));
	Serve(broker);
	listener.connections[publisher].CloseFromPeer();
	Serve(broker);

	std::size_t again = ConnectClient(listener, "pub");
	Queue(listener, again, PublishBytes(0x04U, "in", 9U, "y"));
	Serve(broker);
	VHAL_CHECK(SameBytes(listener.connections[again].written, Concat(ConnackAccepted(), Pubrec(9U))));
	VHAL_CHECK_EQ(broker.GetStatistics().duplicatesNotRouted, 0U);
	VHAL_CHECK_EQ(broker.GetStatistics().messagesAcceptedAtQualityTwo, 2U);
}


// Every count of the QoS 2 module, in one run: a message routed once, a resend, a PUBREL that frees its identifier, a PUBCOMP from the subscriber,
// three identifiers accepted, and a fourth one that closes the connection with the inbound table full.
static void TestStatisticsOfTheQualityTwoModule() {
	exactlyNowMs = 0U;
	ExactlyListener listener;
	AttachClock(listener);
	ExactlyBroker broker(listener);

	std::size_t subscriber = ConnectClient(listener, "sub");
	Queue(listener, subscriber, Subscribe(1U, { { "q", 2U } }));
	Serve(broker);

	std::size_t publisher = ConnectClient(listener, "pub");
	PublishQualityTwo(listener, publisher, 1U, "a");
	Serve(broker);
	Queue(listener, publisher, PublishBytes(0x0CU, "q", 1U, "a"));
	Serve(broker);
	Queue(listener, subscriber, Pubrec(1U));
	Serve(broker);
	Queue(listener, subscriber, Pubcomp(1U));
	Serve(broker);
	Queue(listener, publisher, Pubrel(1U));
	Serve(broker);
	PublishQualityTwo(listener, publisher, 2U, "b");
	Serve(broker);
	PublishQualityTwo(listener, publisher, 3U, "c");
	Serve(broker);
	PublishQualityTwo(listener, publisher, 4U, "d");
	Serve(broker);

	const ExactlyBroker::Statistics statistics = broker.GetStatistics();
	VHAL_CHECK_EQ(statistics.messagesSentAtQualityTwo, 3U);
	VHAL_CHECK_EQ(statistics.pubcompsReceived, 1U);
	VHAL_CHECK_EQ(statistics.messagesAcceptedAtQualityTwo, 3U);
	VHAL_CHECK_EQ(statistics.duplicatesNotRouted, 1U);
	VHAL_CHECK_EQ(statistics.closedByInboundFull, 1U);
	VHAL_CHECK_EQ(statistics.closedByQualityOfServiceTwo, 0U);
	VHAL_CHECK_EQ(statistics.closedByProtocolError, 0U);
	VHAL_CHECK_EQ(statistics.messagesReceived, 3U);
	VHAL_CHECK_EQ(statistics.messagesDelivered, 3U);
}


int main() {
	TestInboundQualityTwoIsRoutedOnceAndAcknowledged();
	TestResendBeforePubrelIsNotRoutedAndGetsPubrecAgain();
	TestPubrelFreesTheIdentifierAndTheSameIdentifierIsNewAgain();
	TestPubrelForAnUnknownIdentifierGetsPubcomp();
	TestFullInboundTableClosesTheConnection();
	TestOutboundFlowToSubscriberGrantedTwo();
	TestQualityTwoMessageToQualityOneSubscriberGoesAtQualityOne();
	TestPubrecForAnUnknownIdentifierCloses();
	TestPubrecForAQualityOneEntryCloses();
	TestSecondPubrecCloses();
	TestPubcompBeforePubrecCloses();
	TestPubcompForAnUnknownIdentifierCloses();
	TestPubackForAQualityTwoEntryCloses();
	TestMixedWindowOfQualityOneAndQualityTwoEntries();
	TestRetainedQualityTwoMessageIsSentAfterSuback();
	TestWillAtQualityTwoIsRoutedAtQualityTwo();
	TestApplicationPublishAtQualityTwoIsSentAtEachGrant();
	TestRefusedPublishAtQualityTwoIsAnsweredAndNotRouted();
	TestCloseClearsBothTables();
	TestStatisticsOfTheQualityTwoModule();
	return VhalCheck::Finish("TestBrokerExactlyOnce");
}
