// The QoS 1 module of the client over FakeTransport and a fake clock: the PUBLISH bytes and the identifier that Publish returns, the PUBACK
// that frees an entry and calls the delivery handler, a full window, a PUBACK for an identifier that is not in flight, Flush (acknowledged,
// and timed out), a close that reports each entry with noConnection, the identifier that skips one in flight across the wrap of 65535, the
// subscriptions at QoS 1, an incoming QoS 1 PUBLISH with its PUBACK bytes, the DUP flag, a Disconnect inside a message handler, an incoming
// QoS 2 PUBLISH, the qualities above the built one, and the size of a client without the module.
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
#include <type_traits>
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


// A PUBACK with the Packet Identifier given (MQTT 3.1.1 section 3.4).
static std::vector<uint8> PubackBytes(uint16 identifier) {
	return Bytes({ 0x40U, 0x02U, HighByte(identifier), LowByte(identifier) });
}


// A PUBLISH at QoS 1 with the flags given (the low nibble of the first byte), on topic with its Packet Identifier and payload (MQTT 3.1.1
// section 3.3). The Remaining Length is two bytes of topic length, the topic, the identifier and the payload.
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


// The SUBSCRIBE of one filter at the Requested QoS given (MQTT 3.1.1 section 3.8.3).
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


// A DISCONNECT (MQTT 3.1.1 section 3.14).
static std::vector<uint8> DisconnectBytes() {
	return Bytes({ 0xE0U, 0x00U });
}


// The fake transport that answers each PUBLISH at QoS 1 with its PUBACK, when answerPublishes is set, except for the identifier withheld.
// It finds the head of a PUBLISH by its exact size: a head with a topic of n bytes is 6 + n bytes, and a payload is written after it.
class PublishAnsweringTransport : public FakeTransport {
public:
	bool answerPublishes = false;
	uint16 withheldIdentifier = 0U;


	ResultStatus Write(std::span<const uint8> bytes, uint32 timeoutMs) {
		ResultStatus status = FakeTransport::Write(bytes, timeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!answerPublishes || bytes.size() < 6U || (bytes[0] & 0xF0U) != 0x30U || (bytes[0] & 0x06U) != 0x02U) {
			return ResultStatus::ok;
		}

		std::size_t topicLength = (static_cast<std::size_t>(bytes[2]) << 8U) | static_cast<std::size_t>(bytes[3]);
		if (bytes.size() != 6U + topicLength) {
			return ResultStatus::ok;
		}

		uint16 identifier = static_cast<uint16>((static_cast<uint16>(bytes[4U + topicLength]) << 8U) | static_cast<uint16>(bytes[5U + topicLength]));
		if (identifier != withheldIdentifier) {
			Queue(PubackBytes(identifier));
		}

		return ResultStatus::ok;
	}
};


static_assert(Mqtt::Transport<PublishAnsweringTransport>, "PublishAnsweringTransport must satisfy Mqtt::Transport");


// The client with no QoS 1 module, which is the default. Its size is the size of the core.
using PlainClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).Clock<&FakeNowMs>();
}>;


// The same client with the module chosen as AtMostOnce, which must cost nothing.
using OffClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).QualityOfService(Mqtt::QualityOfService::AtMostOnce).Clock<&FakeNowMs>();
}>;


// The client with QoS 1 and an in-flight table of 2 entries.
using QosClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<PublishAnsweringTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 2U)
		.Clock<&FakeNowMs>();
}>;


// The client with QoS 1 and an in-flight table of 3 entries, for the close that reports every entry.
using WideClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<PublishAnsweringTransport>()
		.MaxPacketSize(256U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 3U)
		.Clock<&FakeNowMs>();
}>;


// The client with QoS 1 and subscriptions, for the SUBSCRIBE at QoS 1.
using QosSubClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Transport<FakeTransport>()
		.MaxPacketSize(256U)
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.Clock<&FakeNowMs>();
}>;


// The client with subscriptions and no QoS 1 module, for a SUBSCRIBE at QoS 1 that the module does not build.
using PlainSubClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Transport<FakeTransport>().MaxPacketSize(256U).Subscriptions(4U, 64U).Clock<&FakeNowMs>();
}>;


// The size of a client without the QoS 1 module is the size of the core (608 bytes on a 64-bit host, as TestClientSubscribe.cpp pins). The
// module chosen as AtMostOnce is the same type, so it costs nothing. With QoS 1, the client is larger by the delivery handler and the table.
static_assert(sizeof(void*) != 8U || sizeof(PlainClient) == 608U, "MQTT: a client without the QoS 1 module must keep its size of 608 bytes");
static_assert(sizeof(OffClient) == sizeof(PlainClient), "MQTT: QualityOfService(AtMostOnce) must cost nothing");
static_assert(sizeof(QosClient) >= sizeof(PlainClient) + sizeof(QosClient::DeliveryHandlerType) + 2U * sizeof(uint16),
	"MQTT: the QoS 1 module must cost at least its delivery handler and its two entries");


// One outcome that the delivery handler received.
struct DeliveryRecord {
	uint16 identifier = 0U;
	ResultStatus status = ResultStatus::ok;
};


static std::vector<DeliveryRecord> deliveries;


static void RecordDelivery(uint16 identifier, ResultStatus status) {
	deliveries.push_back(DeliveryRecord{ identifier, status });
}


// The message that the handlers copy. The handler's views are valid only during the call, so the test copies them.
struct CapturedMessage {
	int calls = 0;
	std::string topic;
	std::vector<uint8> payload;
	Mqtt::QualityOfService quality = Mqtt::QualityOfService::AtMostOnce;
	bool duplicate = false;
};


static CapturedMessage captured;

// The transport that the QoS handler watches, and the number of bytes it held when the message arrived. A PUBACK is sent after the dispatch,
// so this number is the same as before the PUBLISH.
static PublishAnsweringTransport* observedTransport = nullptr;
static std::size_t writtenDuringDispatch = 0U;


static void CaptureQoSMessage(const QosClient::Message& message) {
	captured.calls++;
	captured.topic.assign(message.topic);
	captured.payload.assign(message.payload.begin(), message.payload.end());
	captured.quality = message.quality;
	captured.duplicate = message.duplicate;
	writtenDuringDispatch = observedTransport->written.size();
}


static QosClient* reentrantClient = nullptr;
static ResultStatus reentrantDisconnect = ResultStatus::ok;


// The handler that calls Disconnect. The PUBACK of the message must not be sent after it.
static void DisconnectFromMessage(const QosClient::Message& message) {
	captured.calls++;
	captured.topic.assign(message.topic);
	reentrantDisconnect = reentrantClient->Disconnect();
}


template <typename ClientType>
static typename ClientType::ConnectOptions OptionsOf() {
	typename ClientType::ConnectOptions options;
	options.clientIdentifier = "abc";
	return options;
}


static QosClient::PublishOptions QualityOne(bool retain) {
	QosClient::PublishOptions options;
	options.quality = Mqtt::QualityOfService::AtLeastOnce;
	options.retain = retain;
	return options;
}


// Publish at QoS 1 gives the bytes of the PUBLISH (retain set, QoS 1: first byte 0x33) with Packet Identifier 1 and a payload of 1, 2, 3, and
// the identifier it returns is 1. The QoS 0 call of the same overload returns 0 and writes the QoS 0 bytes (section 3.3.1).
static void TestQoSOnePublishBytesAndIdentifier() {
	fakeNowMs = 0U;
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	QosClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);

	std::array<uint8, 3> payload{ 1U, 2U, 3U };
	std::size_t before = transport.written.size();
	Result<uint16> first = client.Publish("a/b", std::span<const uint8>(payload), QualityOne(true));
	VHAL_CHECK(!first.IsErr());
	VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));
	std::vector<uint8> expected = Bytes({ 0x33U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 0x01U, 1U, 2U, 3U });
	VHAL_CHECK(WrittenSince(transport, before) == expected);

	QosClient::PublishOptions atMostOnce;
	std::size_t atMostOnceBefore = transport.written.size();
	Result<uint16> zero = client.Publish("a/b", std::span<const uint8>(payload), atMostOnce);
	VHAL_CHECK(!zero.IsErr());
	VHAL_CHECK_EQ(zero.Value(), static_cast<uint16>(0U));
	VHAL_CHECK(WrittenSince(transport, atMostOnceBefore) == Bytes({ 0x30U, 0x08U, 0x00U, 0x03U, 'a', '/', 'b', 1U, 2U, 3U }));
}


// A PUBACK frees the entry and calls the delivery handler with ok. The freed entry takes a new PUBLISH.
static void TestPubackFreesEntryAndCallsDeliveryHandler() {
	fakeNowMs = 0U;
	deliveries.clear();
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	QosClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);

	Result<uint16> first = client.Publish("t", std::span<const uint8>(), QualityOne(false));
	VHAL_CHECK_EQ(first.Value(), static_cast<uint16>(1U));
	VHAL_CHECK(deliveries.empty());

	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());

	Result<uint16> second = client.Publish("t", std::span<const uint8>(), QualityOne(false));
	VHAL_CHECK(!second.IsErr());
	VHAL_CHECK_EQ(second.Value(), static_cast<uint16>(2U));
}


// With the two entries in flight, a third PUBLISH returns filled and writes nothing.
static void TestFullWindowIsFilledAndSendsNothing() {
	fakeNowMs = 0U;
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	QosClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);

	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), QualityOne(false)).IsErr());
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), QualityOne(false)).IsErr());
	int writesBefore = transport.writeCount;
	Result<uint16> third = client.Publish("t", std::span<const uint8>(), QualityOne(false));
	VHAL_CHECK(third.IsErr());
	VHAL_CHECK(third.Error() == ResultStatus::filled);
	VHAL_CHECK_EQ(transport.writeCount, writesBefore);
}


// A PUBACK for an identifier that is not in flight closes the connection with protocolError (MQTT 3.1.1 section 4.8). The entry that was in
// flight is then reported with noConnection, because the close frees every entry.
static void TestPubackForUnknownIdentifierCloses() {
	fakeNowMs = 0U;
	deliveries.clear();
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	QosClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), QualityOne(false)).IsErr());

	transport.Queue(PubackBytes(9U));
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK_EQ(deliveries[0].identifier, static_cast<uint16>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
}


// Flush returns ok once the PUBACK has come, and it takes no time when nothing is in flight.
static void TestFlushSucceedsWhenAcknowledged() {
	fakeNowMs = 0U;
	deliveries.clear();
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	QosClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK_EQ(client.Flush(0U), ResultStatus::ok);

	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), QualityOne(false)).IsErr());
	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Flush(1000U), ResultStatus::ok);
	VHAL_CHECK_EQ(fakeNowMs, 0U);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(client.IsConnected());
}


// Flush with no PUBACK times out after exactly the time given, and the connection stays open with the entry in flight. The PUBACK that comes
// later is still taken, and then Flush returns ok.
static void TestFlushTimesOutAndKeepsTheConnection() {
	fakeNowMs = 0U;
	deliveries.clear();
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	QosClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), QualityOne(false)).IsErr());

	VHAL_CHECK_EQ(client.Flush(300U), ResultStatus::timeout);
	VHAL_CHECK_EQ(fakeNowMs, 300U);
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK(deliveries.empty());

	transport.Queue(PubackBytes(1U));
	VHAL_CHECK_EQ(client.Flush(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);
}


// A close reports every entry in flight with noConnection, in slot order, and frees it. Disconnect is one close, and a peer close is another.
static void TestCloseReportsEveryEntryWithNoConnection() {
	fakeNowMs = 0U;
	deliveries.clear();
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	WideClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<WideClient>()), ResultStatus::ok);
	client.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), WideClient::PublishOptions{ Mqtt::QualityOfService::AtLeastOnce, false }).IsErr());
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), WideClient::PublishOptions{ Mqtt::QualityOfService::AtLeastOnce, false }).IsErr());
	VHAL_CHECK(!client.Publish("t", std::span<const uint8>(), WideClient::PublishOptions{ Mqtt::QualityOfService::AtLeastOnce, false }).IsErr());
	VHAL_CHECK(deliveries.empty());

	VHAL_CHECK_EQ(client.Disconnect(), ResultStatus::ok);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(3U));
	for (std::size_t index = 0; index < 3U; index++) {
		VHAL_CHECK_EQ(deliveries[index].identifier, static_cast<uint16>(index + 1U));
		VHAL_CHECK(deliveries[index].status == ResultStatus::noConnection);
	}

	deliveries.clear();
	PublishAnsweringTransport peerTransport;
	peerTransport.clockMs = &fakeNowMs;
	peerTransport.Queue(ConnackOk());
	WideClient peerClient(peerTransport);
	VHAL_CHECK_EQ(peerClient.Connect("broker", 1883U, OptionsOf<WideClient>()), ResultStatus::ok);
	peerClient.SetDeliveryHandler(&RecordDelivery);
	VHAL_CHECK(!peerClient.Publish("t", std::span<const uint8>(), WideClient::PublishOptions{ Mqtt::QualityOfService::AtLeastOnce, false }).IsErr());
	peerTransport.CloseFromPeer();
	VHAL_CHECK_EQ(peerClient.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(deliveries.size(), static_cast<std::size_t>(1U));
	VHAL_CHECK(deliveries[0].status == ResultStatus::noConnection);
}


// The identifier skips one that is in flight across the wrap of 65535. The first PUBLISH takes identifier 1, and its PUBACK is withheld. Every
// later PUBLISH is acknowledged at once, so the identifiers run 2 to 65535, then wrap to 1, which is in flight, so the next one is 2.
static void TestIdentifierSkipsAnInFlightOneAcrossTheWrap() {
	fakeNowMs = 0U;
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	QosClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);

	Result<uint16> held = client.Publish("t", std::span<const uint8>(), QualityOne(false));
	VHAL_CHECK_EQ(held.Value(), static_cast<uint16>(1U));

	transport.answerPublishes = true;
	transport.withheldIdentifier = 1U;
	for (uint32 expected = 2U; expected <= 65535U; expected++) {
		Result<uint16> published = client.Publish("t", std::span<const uint8>(), QualityOne(false));
		VHAL_CHECK(!published.IsErr());
		VHAL_CHECK_EQ(published.Value(), static_cast<uint16>(expected));
		VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	}

	Result<uint16> wrapped = client.Publish("t", std::span<const uint8>(), QualityOne(false));
	VHAL_CHECK(!wrapped.IsErr());
	VHAL_CHECK_EQ(wrapped.Value(), static_cast<uint16>(2U));
	VHAL_CHECK(client.IsConnected());
}


// A SUBSCRIBE at QoS 1 is granted 1, and a grant of 0 for a request of 1 is ok too. A grant of 2 for a request of 1 is a protocol error.
static void TestSubscribeAtQoSOneIsGrantedAndGrantZeroIsOk() {
	fakeNowMs = 0U;
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(SubackBytes(1U, { 0x01U }));
	transport.Queue(SubackBytes(2U, { 0x00U }));
	QosSubClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosSubClient>()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Subscribe("a/b", +[](const QosSubClient::Message&) {}, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), SubscribeBytes(1U, "a/b", 0x01U)));

	VHAL_CHECK_EQ(client.Subscribe("c/d", +[](const QosSubClient::Message&) {}, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::ok);
	VHAL_CHECK(client.IsConnected());

	FakeTransport refused;
	refused.clockMs = &fakeNowMs;
	refused.Queue(ConnackOk());
	refused.Queue(SubackBytes(1U, { 0x02U }));
	QosSubClient refusedClient(refused);
	VHAL_CHECK_EQ(refusedClient.Connect("broker", 1883U, OptionsOf<QosSubClient>()), ResultStatus::ok);
	VHAL_CHECK_EQ(refusedClient.Subscribe("a/b", +[](const QosSubClient::Message&) {}, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::protocolError);
	VHAL_CHECK(!refusedClient.IsConnected());
}


// An incoming QoS 1 PUBLISH is dispatched to the catch-all, and the PUBACK with its identifier follows the dispatch (MQTT 3.1.1 section 4.3.2).
static void TestIncomingQoSOneIsDispatchedAndAcknowledged() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	observedTransport = &transport;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x02U, "a/b", 0x002AU, { 9U }));
	QosClient client(transport);
	client.SetMessageHandler(&CaptureQoSMessage);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);

	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(captured.calls, 1);
	VHAL_CHECK(captured.topic == "a/b");
	VHAL_CHECK(captured.payload == std::vector<uint8>({ 9U }));
	VHAL_CHECK(captured.quality == Mqtt::QualityOfService::AtLeastOnce);
	VHAL_CHECK(!captured.duplicate);
	VHAL_CHECK_EQ(writtenDuringDispatch, before);
	VHAL_CHECK(WrittenSince(transport, before) == Bytes({ 0x40U, 0x02U, 0x00U, 0x2AU }));
	VHAL_CHECK(client.IsConnected());
	observedTransport = nullptr;
}


// A QoS 1 PUBLISH with the DUP flag set is dispatched, with the duplicate flag in the message, and it is acknowledged (MQTT 3.1.1 section
// 4.3.2, MQTT-4.3.2-2: a PUBLISH after a PUBACK is a new publication whatever its DUP flag).
static void TestDupFlagStillDispatchesQoSOne() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	observedTransport = &transport;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x0AU, "a/b", 0x0007U, { 1U }));
	QosClient client(transport);
	client.SetMessageHandler(&CaptureQoSMessage);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);

	std::size_t before = transport.written.size();
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::ok);
	VHAL_CHECK_EQ(captured.calls, 1);
	VHAL_CHECK(captured.duplicate);
	VHAL_CHECK(WrittenSince(transport, before) == Bytes({ 0x40U, 0x02U, 0x00U, 0x07U }));
	observedTransport = nullptr;
}


// A Disconnect inside the message handler closes the connection, so no PUBACK is sent: after the connect, the only write is the DISCONNECT.
static void TestDisconnectInHandlerSendsNoPuback() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x02U, "a/b", 0x002AU, { 9U }));
	QosClient client(transport);
	client.SetMessageHandler(&DisconnectFromMessage);
	reentrantClient = &client;
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);

	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::noConnection);
	VHAL_CHECK_EQ(captured.calls, 1);
	VHAL_CHECK(reentrantDisconnect == ResultStatus::ok);
	VHAL_CHECK(transport.written == Concat(DefaultConnect(), DisconnectBytes()));
	VHAL_CHECK(!client.IsConnected());
	reentrantClient = nullptr;
}


// An incoming QoS 2 PUBLISH is a protocol error, with or without the QoS 1 module: the client never asks for QoS 2, and the connection closes.
static void TestIncomingQoSTwoIsProtocolError() {
	fakeNowMs = 0U;
	captured = CapturedMessage{};
	FakeTransport plainTransport;
	plainTransport.clockMs = &fakeNowMs;
	plainTransport.Queue(ConnackOk());
	plainTransport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0001U, { 9U }));
	PlainClient plainClient(plainTransport);
	plainClient.SetMessageHandler(+[](const PlainClient::Message&) {
		captured.calls++;
	});
	VHAL_CHECK_EQ(plainClient.Connect("broker", 1883U, OptionsOf<PlainClient>()), ResultStatus::ok);
	VHAL_CHECK_EQ(plainClient.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!plainClient.IsConnected());
	VHAL_CHECK_EQ(captured.calls, 0);

	captured = CapturedMessage{};
	PublishAnsweringTransport transport;
	transport.clockMs = &fakeNowMs;
	observedTransport = &transport;
	transport.Queue(ConnackOk());
	transport.Queue(PublishWithIdentifier(0x04U, "a/b", 0x0001U, { 9U }));
	QosClient client(transport);
	client.SetMessageHandler(&CaptureQoSMessage);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);
	VHAL_CHECK_EQ(client.Poll(0U), ResultStatus::protocolError);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK_EQ(captured.calls, 0);
	observedTransport = nullptr;
}


// A quality above the one the builder built returns notSupported, with nothing sent. The client without the module refuses QoS 1 in Publish
// and in Subscribe, and the QoS 1 client refuses QoS 2.
static void TestQualityAboveBuiltIsNotSupported() {
	fakeNowMs = 0U;
	FakeTransport transport;
	transport.clockMs = &fakeNowMs;
	transport.Queue(ConnackOk());
	PlainClient client(transport);
	VHAL_CHECK_EQ(client.Connect("broker", 1883U, OptionsOf<PlainClient>()), ResultStatus::ok);
	int writesBefore = transport.writeCount;

	PlainClient::PublishOptions atLeastOnce;
	atLeastOnce.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> refused = client.Publish("t", std::span<const uint8>(), atLeastOnce);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK(refused.Error() == ResultStatus::notSupported);
	VHAL_CHECK_EQ(transport.writeCount, writesBefore);

	FakeTransport subTransport;
	subTransport.clockMs = &fakeNowMs;
	subTransport.Queue(ConnackOk());
	PlainSubClient subClient(subTransport);
	VHAL_CHECK_EQ(subClient.Connect("broker", 1883U, OptionsOf<PlainSubClient>()), ResultStatus::ok);
	int subWritesBefore = subTransport.writeCount;
	VHAL_CHECK_EQ(subClient.Subscribe("a/b", +[](const PlainSubClient::Message&) {}, Mqtt::QualityOfService::AtLeastOnce), ResultStatus::notSupported);
	VHAL_CHECK_EQ(subTransport.writeCount, subWritesBefore);

	PublishAnsweringTransport qosTransport;
	qosTransport.clockMs = &fakeNowMs;
	qosTransport.Queue(ConnackOk());
	QosClient qosClient(qosTransport);
	VHAL_CHECK_EQ(qosClient.Connect("broker", 1883U, OptionsOf<QosClient>()), ResultStatus::ok);
	QosClient::PublishOptions exactlyOnce;
	exactlyOnce.quality = Mqtt::QualityOfService::ExactlyOnce;
	Result<uint16> qosRefused = qosClient.Publish("t", std::span<const uint8>(), exactlyOnce);
	VHAL_CHECK(qosRefused.IsErr());
	VHAL_CHECK(qosRefused.Error() == ResultStatus::notSupported);
	VHAL_CHECK_EQ(qosTransport.writeCount, 1);
}


int main() {
	TestQoSOnePublishBytesAndIdentifier();
	TestPubackFreesEntryAndCallsDeliveryHandler();
	TestFullWindowIsFilledAndSendsNothing();
	TestPubackForUnknownIdentifierCloses();
	TestFlushSucceedsWhenAcknowledged();
	TestFlushTimesOutAndKeepsTheConnection();
	TestCloseReportsEveryEntryWithNoConnection();
	TestIdentifierSkipsAnInFlightOneAcrossTheWrap();
	TestSubscribeAtQoSOneIsGrantedAndGrantZeroIsOk();
	TestIncomingQoSOneIsDispatchedAndAcknowledged();
	TestDupFlagStillDispatchesQoSOne();
	TestDisconnectInHandlerSendsNoPuback();
	TestIncomingQoSTwoIsProtocolError();
	TestQualityAboveBuiltIsNotSupported();
	return VhalCheck::Finish("TestClientQualityOfService");
}
