// The QoS 2 module of the client over FakeTransport and a fake clock. Outbound: the flow of PUBLISH, PUBREL and PUBCOMP with the delivery handler
// called with ok; a PUBREC for an identifier that is not in flight, a PUBREC twice, a PUBCOMP before the PUBREC, a PUBACK for a QoS 2 entry and a
// PUBREC for a QoS 1 entry, each closing the connection; a window that mixes QoS 1 and QoS 2 and completes out of order; a close that reports
// the entries in both states; Flush through PUBREC and PUBCOMP. Inbound: a QoS 2 message dispatched once and answered with PUBREC; a resend before
// the PUBREL that is not dispatched again; the PUBREL that frees an identifier and sends PUBCOMP; a PUBREL for an unknown identifier; a full
// inbound table; a Disconnect inside a handler; the inbound table cleared by a close. Subscriptions at QoS 2 with the grant of 2 and of 1. The
// size of a client with QoS 2 against the same client with QoS 1 only.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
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


static uint8 HighByte(uint16 value) {
	return static_cast<uint8>(value >> 8U);
}


static uint8 LowByte(uint16 value) {
	return static_cast<uint8>(value & 0xFFU);
}


static std::vector<uint8> Bytes(std::initializer_list<uint8> values) {
	return std::vector<uint8>(values);
}


static std::vector<uint8> Concat(const std::vector<uint8>& first, const std::vector<uint8>& second) {
	std::vector<uint8> joined = first;
	joined.insert(joined.end(), second.begin(), second.end());
	return joined;
}


// The bytes that a transport holds after the given position, for a test that checks the writes of one call.
static std::vector<uint8> WrittenSince(const FakeTransport& transport, std::size_t position) {
	return std::vector<uint8>(transport.written.begin() + static_cast<std::ptrdiff_t>(position), transport.written.end());
}


// A CONNACK with return code 0 and no Session Present (MQTT 3.1.1 section 3.2).
static std::vector<uint8> ConnackOk() {
	return Bytes({ 0x20U, 0x02U, 0x00U, 0x00U });
}


// The CONNECT of the default options with client identifier "abc", Clean Session 1 and Keep Alive 60 (MQTT 3.1.1 section 3.1, 17 bytes).
static std::vector<uint8> DefaultConnect() {
	return Bytes({ 0x10U, 0x0FU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, 0x03U, 'a', 'b', 'c' });
}


// A DISCONNECT (MQTT 3.1.1 section 3.14).
static std::vector<uint8> DisconnectBytes() {
	return Bytes({ 0xE0U, 0x00U });
}


// A PUBACK with the Packet Identifier given (MQTT 3.1.1 section 3.4).
static std::vector<uint8> PubackBytes(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBREC with the Packet Identifier given (MQTT 3.1.1 section 3.5).
static std::vector<uint8> PubrecBytes(uint16 identifier) {
	return Bytes({ 0x50U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBREL with the Packet Identifier given, with the flags 0010 (MQTT 3.1.1 section 3.6).
static std::vector<uint8> PubrelBytes(uint16 identifier) {
	return Bytes({ 0x62U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBCOMP with the Packet Identifier given (MQTT 3.1.1 section 3.7).
static std::vector<uint8> PubcompBytes(uint16 identifier) {
	return Bytes({ 0x70U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBLISH with the flags given (the low nibble of the first byte), on topic with its Packet Identifier and payload (MQTT 3.1.1 section 3.3).
// The Remaining Length is two bytes of topic length, the topic, the identifier and the payload.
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


// The SUBSCRIBE of one filter at the requested QoS given (MQTT 3.1.1 section 3.8.3).
static std::vector<uint8> SubscribeBytes(uint16 identifier, std::string_view filter, uint8 quality) {
	std::vector<uint8> bytes = { 0x82U, static_cast<uint8>(2U + 2U + filter.size() + 1U), HighByte(identifier), LowByte(identifier),
		HighByte(static_cast<uint16>(filter.size())), LowByte(static_cast<uint16>(filter.size())) };
	for (char character : filter) {
		bytes.push_back(static_cast<uint8>(character));
	}

	bytes.push_back(quality);
	return bytes;
}


// A SUBACK with the Packet Identifier and the return codes given (MQTT 3.1.1 section 3.9).
static std::vector<uint8> SubackBytes(uint16 identifier, std::initializer_list<uint8> codes) {
	std::vector<uint8> bytes = { 0x90U, static_cast<uint8>(2U + codes.size()), HighByte(identifier), LowByte(identifier) };
	bytes.insert(bytes.end(), codes.begin(), codes.end());
	return bytes;
}


// The client with QoS 2, an outbound table of 2 entries and an inbound table of 2.
using TwoClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U).Clock<&FakeNowMs>();
}>;


// The client with QoS 2 and 3 entries, for the close that reports entries in both states.
using ThreeClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 3U).Clock<&FakeNowMs>();
}>;


// The client with QoS 2, 2 entries and subscriptions, for the SUBSCRIBE at QoS 2.
using SubscribeClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 2U)
		.Clock<&FakeNowMs>();
}>;


// The client with QoS 1 only and 2 entries: the same table as TwoClient, without the inbound table of QoS 2.
using QosOnlyClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 2U).Clock<&FakeNowMs>();
}>;


// The size of a client with QoS 1 and 2 entries is the same as before the QoS 2 module (640 bytes on a 64-bit host, as TestClientQualityOfService.cpp
// pins for two entries). With QoS 2 the client is larger by the inbound table, two identifiers of two bytes each, and the state of each outbound entry.
static_assert(sizeof(void*) != 8U || sizeof(QosOnlyClient) == 640U, "MQTT: a client with QoS 1 and 2 entries must keep its size of 640 bytes");
static_assert(sizeof(void*) != 8U || sizeof(TwoClient) == 648U, "MQTT: a client with QoS 2 and 2 entries must be 648 bytes on a 64-bit host");
static_assert(sizeof(TwoClient) >= sizeof(QosOnlyClient) + 2U * 2U * sizeof(uint16), "MQTT: the QoS 2 module must cost at least its inbound table");


// One outcome that the delivery handler received.
struct DeliveryRecord {
	uint16 identifier = 0U;
	ResultStatus status = ResultStatus::ok;
};


static std::vector<DeliveryRecord> deliveries;


static void RecordDelivery(uint16 identifier, ResultStatus status) {
	deliveries.push_back(DeliveryRecord{ identifier, status });
}


// One message that the message handler received. The views are copied, since they are valid only during the call.
struct InboundRecord {
	std::string topic;
	std::vector<uint8> payload;
	Mqtt::QualityOfService quality = Mqtt::QualityOfService::AtMostOnce;
	bool duplicate = false;
};


static std::vector<InboundRecord> dispatched;


static void RecordInbound(const TwoClient::Message& message) {
	InboundRecord record;
	record.topic.assign(message.topic);
	record.payload.assign(message.payload.begin(), message.payload.end());
	record.quality = message.quality;
	record.duplicate = message.duplicate;
	dispatched.push_back(record);
}


static TwoClient* reentrantClient = nullptr;
static ResultStatus reentrantDisconnect = ResultStatus::ok;


// The message handler that closes the connection. The PUBREC of the message must not be sent after it.
static void DisconnectFromMessage(const TwoClient::Message& message) {
	RecordInbound(message);
	reentrantDisconnect = reentrantClient->Disconnect();
}


template <typename ClientType>
static typename ClientType::ConnectOptions OptionsOf() {
	typename ClientType::ConnectOptions options;
	options.clientIdentifier = "abc";
	return options;
}


template <typename ClientType>
static typename ClientType::PublishOptions OptionsAt(Mqtt::QualityOfService quality) {
	typename ClientType::PublishOptions options;
	options.quality = quality;
	return options;
}


// Publish at QoS 2 with a payload of 1, 2, 3 gives the PUBLISH bytes with Packet Identifier 1, and the flags 0100 (section 3.3.1). The PUBREC
// makes the client send PUBREL with the same identifier (section 4.3.3), and the PUBCOMP then frees the entry and calls the delivery handler
// with ok. The delivery handler is not called before the PUBCOMP.
static void TestOutboundFlowSendsPublishAndPubrelThenDeliversOk() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);

	std::array<uint8, 3> payload{ 1U, 2U, 3U };
	std::size_t before = transport.written.size();
	Result<uint16> published = client.Publish("a/b", std::span<const uint8>(payload), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce));
	VHAL_CHECK(!published.IsErr());
	VHAL_CHECK_EQ(published.Value(), static_cast<uint16>(1U));
	VHAL_CHECK(WrittenSince(transport, before) == Bytes({ 0x34U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 0x01U, 1U, 2U, 3U }));
	VHAL_CHECK(deliveries.empty());

	transport.Queue(PubrecBytes(1U));
	before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == PubrelBytes(1U));
	VHAL_CHECK(deliveries.empty());

	transport.Queue(PubcompBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());
}


// A PUBREC for an identifier that is not in flight closes the connection with protocolError. The entry in flight is then reported with noConnection.
static void TestPubrecForUnknownIdentifierCloses() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());

	transport.Queue(PubrecBytes(9U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), Bytes({ 0x34U, 0x05U, 0x00U, 0x01U, 't', 0x00U, 0x01U })));
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
}


// A second PUBREC for an entry that already waits for its PUBCOMP closes the connection with protocolError. Only one PUBREL was sent, and the
// entry is reported with noConnection in its second state.
static void TestPubrecTwiceCloses() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());

	transport.Queue(PubrecBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(deliveries.empty());

	transport.Queue(PubrecBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), Concat(Bytes({ 0x34U, 0x05U, 0x00U, 0x01U, 't', 0x00U, 0x01U }), PubrelBytes(1U))));
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
}


// A PUBCOMP before the PUBREC closes the connection with protocolError: the entry does not wait for its PUBCOMP, and no PUBREL is sent.
static void TestPubcompBeforePubrecCloses() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());

	transport.Queue(PubcompBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), Bytes({ 0x34U, 0x05U, 0x00U, 0x01U, 't', 0x00U, 0x01U })));
}


// A PUBACK for a QoS 2 entry closes the connection with protocolError: section 3.4 says a PUBACK answers a QoS 1 PUBLISH, and the entry is then
// reported with noConnection.
static void TestPubackForQoSTwoEntryCloses() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());

	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
}


// A PUBREC for a QoS 1 entry closes the connection with protocolError: the QoS 1 entry waits for its PUBACK, not for a PUBREC.
static void TestPubrecForQoSOneEntryCloses() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::AtLeastOnce)).IsErr());

	transport.Queue(PubrecBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
}


// A window of one QoS 1 entry and one QoS 2 entry, completed out of order: the QoS 2 entry (identifier 2) gets its PUBREC and PUBCOMP first, then the
// QoS 1 entry (identifier 1) gets its PUBACK. Each delivery reports its own identifier, and the freed window takes the next PUBLISH.
static void TestMixedWindowCompletesOutOfOrder() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);

	Result<uint16> first = client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::AtLeastOnce));
	VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));
	Result<uint16> second = client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce));
	VHAL_CHECK_EQ(second.Value(), static_cast<uint16>(2U));

	transport.Queue(PubrecBytes(2U));
	transport.Queue(PubcompBytes(2U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(2U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);

	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(2U));
	VHAL_CHECK_EQ(deliveries[1].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[1].status == ResultStatus::ok);
	VHAL_CHECK_EQ(client.Flush(0U), ResultStatus::ok);

	Result<uint16> third = client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce));
	VHAL_CHECK(!third.IsErr());
	VHAL_CHECK_EQ(third.Value(), static_cast<uint16>(3U));
}


// A close with entries in both states reports each one with noConnection, in slot order: identifier 1 waits for its PUBCOMP, identifier 2 for its
// PUBREC, and identifier 3 is a QoS 1 entry. Disconnect writes its packet first, so the DISCONNECT is the last write.
static void TestCloseReportsEntriesInBothStates() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	ThreeClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<ThreeClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);

	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<ThreeClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());
	transport.Queue(PubrecBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<ThreeClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<ThreeClient>(Mqtt::QualityOfService::AtLeastOnce)).IsErr());
	VHAL_CHECK(deliveries.empty());

	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(3U));
	for (std::size_t index = 0; index < 3U; index++) {
		VHAL_CHECK_EQ(deliveries[index].identifier, static_cast<uint16>(index + 1U));
		VHAL_CHECK(deliveries[index].status == ResultStatus::noConnection);
	}

	VHAL_CHECK(WrittenSince(transport, transport.written.size() - 2U) == DisconnectBytes());
}


// Flush waits through the PUBREC (which makes the PUBREL) and the PUBCOMP. With the PUBREC only, Flush times out after the time given, with the
// PUBREL sent and the entry waiting for its PUBCOMP. The PUBCOMP that comes later completes it, and Flush then returns ok.
static void TestFlushWaitsThroughPubrecAndPubcomp() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());

	transport.Queue(PubrecBytes(1U));
	VHAL_CHECK_EQ(client.Flush(300U), ResultStatus::timeout);
	VHAL_CHECK_EQ(fakeNowMs, 300U);
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), Concat(Bytes({ 0x34U, 0x05U, 0x00U, 0x01U, 't', 0x00U, 0x01U }), PubrelBytes(1U))));
	VHAL_CHECK(deliveries.empty());

	transport.Queue(PubcompBytes(1U));
	VHAL_CHECK_EQ(client.Flush(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
}


// The flow of Flush without a wait: the PUBREC and the PUBCOMP are both queued, so one Flush takes both and returns ok at once.
static void TestFlushReturnsOkWhenPubrecAndPubcomp() {
	fakeNowMs = 0U;
	deliveries.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	TwoClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), OptionsAt<TwoClient>(Mqtt::QualityOfService::ExactlyOnce)).IsErr());

	transport.Queue(PubrecBytes(1U));
	transport.Queue(PubcompBytes(1U));
	VHAL_CHECK_EQ(client.Flush(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 0U);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());
}


// An incoming QoS 2 PUBLISH is dispatched once, and the client answers it with PUBREC with the same identifier (MQTT 3.1.1 section 4.3.3, the
// receiver's steps). The DUP flag is 0 here.
static void TestInboundQoSTwoDispatchedOnceAndAnsweredWithPubrec() {
	fakeNowMs = 0U;
	dispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0042U, { 9U }));
	TwoClient client(transport);
	client.SetMessageHandler(&RecordInbound);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);

	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(dispatched[0].topic == "a/b");
	VHAL_CHECK(dispatched[0].payload == std::vector<uint8>({ 9U }));
	VHAL_CHECK(dispatched[0].quality == Mqtt::QualityOfService::ExactlyOnce);
	VHAL_CHECK(!dispatched[0].duplicate);
	VHAL_CHECK(WrittenSince(transport, before) == PubrecBytes(0x0042U));
	VHAL_CHECK(client.IsConnected());
}


// Until the PUBREL, a PUBLISH with the identifier of a message held is a resend: it is not dispatched again, and each one is answered with PUBREC.
// The DUP flag does not decide this; the identifier does (MQTT 3.1.1 section 4.3.3). Here two resends have DUP set and one does not.
static void TestResendBeforePubrelIsNotDispatchedAgain() {
	fakeNowMs = 0U;
	dispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0042U, { 9U }));
	transport.Queue(PublishWithIdentifier(0x0CU, "a/b", 0x0042U, { 9U }));
	transport.Queue(PublishWithIdentifier(0x0CU, "a/b", 0x0042U, { 9U }));
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0042U, { 9U }));
	TwoClient client(transport);
	client.SetMessageHandler(&RecordInbound);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);

	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(!dispatched[0].duplicate);
	VHAL_CHECK(WrittenSince(transport, before) == Bytes({ 0x50U, 0x02U, 0x00U, 0x42U, 0x50U, 0x02U, 0x00U, 0x42U, 0x50U, 0x02U, 0x00U, 0x42U,
		0x50U, 0x02U, 0x00U, 0x42U }));
	VHAL_CHECK(client.IsConnected());
}


// A PUBREL releases the identifier and gets a PUBCOMP with it (MQTT 3.1.1 section 4.3.3). After the PUBCOMP the same identifier is a new message,
// so the next PUBLISH with it is dispatched again and answered with PUBREC.
static void TestPubrelFreesIdentifierAndSendsPubcomp() {
	fakeNowMs = 0U;
	dispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0042U, { 9U }));
	TwoClient client(transport);
	client.SetMessageHandler(&RecordInbound);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(1U));

	transport.Queue(PubrelBytes(0x0042U));
	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == PubcompBytes(0x0042U));
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(1U));

	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0042U, { 8U }));
	before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(2U));
	VHAL_CHECK(dispatched[1].payload == std::vector<uint8>({ 8U }));
	VHAL_CHECK(WrittenSince(transport, before) == PubrecBytes(0x0042U));
}


// A PUBREL for an identifier that the table does not hold still gets its PUBCOMP with the same identifier (MQTT 3.1.1 section 4.3.3). Nothing is
// dispatched, and the connection stays open.
static void TestPubrelForUnknownIdentifierGetsPubcomp() {
	fakeNowMs = 0U;
	dispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PubrelBytes(0x0007U));
	TwoClient client(transport);
	client.SetMessageHandler(&RecordInbound);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);

	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, before) == PubcompBytes(0x0007U));
	VHAL_CHECK(dispatched.empty());
	VHAL_CHECK(client.IsConnected());
}


// The inbound table holds two identifiers. The third new QoS 2 PUBLISH finds it full, so the connection closes with filled, before anything is
// dispatched or answered. The first two were dispatched and answered (inFlight bounds the messages that wait for their PUBREL).
static void TestFullInboundTableCloses() {
	fakeNowMs = 0U;
	dispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0001U, { 1U }));
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0002U, { 2U }));
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0003U, { 3U }));
	TwoClient client(transport);
	client.SetMessageHandler(&RecordInbound);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::filled);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(2U));
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), Concat(PubrecBytes(0x0001U), PubrecBytes(0x0002U))));
}


// A Disconnect inside the message handler closes the connection, so no PUBREC is sent: after the connect, the writes are the DISCONNECT only.
// The close clears the inbound table, so the same identifier on the next connection is a new message and is dispatched.
static void TestDisconnectInHandlerSendsNoPubrec() {
	fakeNowMs = 0U;
	dispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x002AU, { 9U }));
	TwoClient client(transport);
	client.SetMessageHandler(&DisconnectFromMessage);
	reentrantClient = &client;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(reentrantDisconnect == ResultStatus::ok);
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), Bytes({ 0xE0U, 0x00U })));
	VHAL_CHECK(!client.IsConnected());

	client.SetMessageHandler(&RecordInbound);
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x002AU, { 9U }));
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(2U));
	VHAL_CHECK(WrittenSince(transport, before) == PubrecBytes(0x002AU));
	reentrantClient = nullptr;
}


// The inbound table is cleared by every close (MQTT 3.1.1 section 4.1: without a session store nothing survives the connection). Here a protocol
// error closes the connection after the message was dispatched; the same identifier on the next connection is a new message.
static void TestCloseClearsInboundTable() {
	fakeNowMs = 0U;
	dispatched.clear();
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0042U, { 9U }));
	transport.Queue(PubcompBytes(0x0099U));
	TwoClient client(transport);
	client.SetMessageHandler(&RecordInbound);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(1U));

	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0042U, { 9U }));
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<TwoClient>()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(dispatched.size(), static_cast<std::size_t>(2U));
	VHAL_CHECK(client.IsConnected());
}


// SUBSCRIBE at QoS 2 is granted 2, and a grant of 1 below the request is ok too (MQTT 3.1.1 section 3.8.4: the granted QoS may be lower).
static void TestSubscribeAtQoSTwoIsGrantedTwoAndOne() {
	fakeNowMs = 0U;
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(SubackBytes(1U, { 0x02U }));
	transport.Queue(SubackBytes(2U, { 0x01U }));
	SubscribeClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<SubscribeClient>()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("a/b", +[](const SubscribeClient::Message&) {}, Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), SubscribeBytes(1U, "a/b", 0x02U)));

	VHAL_CHECK_EQ(client.Subscribe("c/d", +[](const SubscribeClient::Message&) {}, Mqtt::QualityOfService::ExactlyOnce), ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());
}


int main() {
	TestOutboundFlowSendsPublishAndPubrelThenDeliversOk();
	TestPubrecForUnknownIdentifierCloses();
	TestPubrecTwiceCloses();
	TestPubcompBeforePubrecCloses();
	TestPubackForQoSTwoEntryCloses();
	TestPubrecForQoSOneEntryCloses();
	TestMixedWindowCompletesOutOfOrder();
	TestCloseReportsEntriesInBothStates();
	TestFlushWaitsThroughPubrecAndPubcomp();
	TestFlushReturnsOkWhenPubrecAndPubcomp();
	TestInboundQoSTwoDispatchedOnceAndAnsweredWithPubrec();
	TestResendBeforePubrelIsNotDispatchedAgain();
	TestPubrelFreesIdentifierAndSendsPubcomp();
	TestPubrelForUnknownIdentifierGetsPubcomp();
	TestFullInboundTableCloses();
	TestDisconnectInHandlerSendsNoPubrec();
	TestCloseClearsInboundTable();
	TestSubscribeAtQoSTwoIsGrantedTwoAndOne();
	return VhalCheck::Finish("TestClientExactlyOnce");
}
