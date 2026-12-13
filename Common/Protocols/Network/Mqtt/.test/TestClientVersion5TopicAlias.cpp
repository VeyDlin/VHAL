// The MQTT 5.0 client's Topic Aliases (TopicAliases() in the builder), over FakeTransport and the simulated clock (MQTT 5.0 sections 3.1.2.11.5, 3.2.2.3.8,
// 3.3.2.3.4, 3.3.4 and 4.13). The CONNECT carries Topic Alias Maximum when the inbound table is built, and the bytes of a client without it are unchanged.
// Inbound: a topic with an alias sets the mapping, an empty topic takes the topic of its alias, an unknown alias is a Protocol Error, an alias of 0 or above
// the maximum and a topic longer than the table are DISCONNECTs, and the table starts empty on each connection. Outbound: the automatic policy defines an
// alias, uses it, redefines the least recently used one when the table is full, caps at the server's maximum, sends no alias for an empty or a long topic.
// A resend after a reconnect sends the full topic with no alias. Every server byte is written out here, not derived from the encoder.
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
#include <span>
#include <string>
#include <vector>


// The clock that the client reads: the low 32 bits of the simulated system clock (VhalSim::SetMs moves it).
static uint32 SimulatedNowMs() {
	return static_cast<uint32>(VhalSim::clockMs);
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


// The CONNECT of the default options of a 5.0 client with no Topic Alias Maximum: Clean Start 1, Keep Alive 60, the Client Identifier "c", and the
// Maximum Packet Size 256.
static std::vector<uint8> ConnectWithoutAliases() {
	return Bytes({ 0x10U, 0x13U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x3CU, 0x05U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U,
		0x01U, 'c' });
}


// The CONNECT of the default options with the Topic Alias Maximum 4 (section 3.1.2.11.5): the Maximum Packet Size, then the Topic Alias Maximum.
static std::vector<uint8> ConnectWithTopicAliasMaximumFour() {
	return Bytes({ 0x10U, 0x16U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x3CU, 0x08U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U, 0x22U,
		0x00U, 0x04U, 0x00U, 0x01U, 'c' });
}


// A CONNACK with Session Present 0, Reason Code 0 and no properties (MQTT 5.0 section 3.2).
static std::vector<uint8> Connack5Ok() {
	return Bytes({ 0x20U, 0x03U, 0x00U, 0x00U, 0x00U });
}


// A CONNACK with Session Present 0, Reason Code 0 and the Topic Alias Maximum (MQTT 5.0 section 3.2.2.3.8).
static std::vector<uint8> Connack5WithTopicAliasMaximum(uint8 maximum) {
	return Bytes({ 0x20U, 0x06U, 0x00U, 0x00U, 0x03U, 0x22U, 0x00U, maximum });
}


// A CONNACK with Session Present 1, Reason Code 0 and the Topic Alias Maximum.
static std::vector<uint8> Connack5SessionPresentWithTopicAliasMaximum(uint8 maximum) {
	return Bytes({ 0x20U, 0x06U, 0x01U, 0x00U, 0x03U, 0x22U, 0x00U, maximum });
}


// A CONNACK with the Topic Alias Maximum 4 and a Maximum Packet Size of 24, which a PUBLISH of a 16-byte topic with its alias does not fit.
static std::vector<uint8> Connack5WithTopicAliasMaximumFourAndPacketSizeTwentyFour() {
	return Bytes({ 0x20U, 0x0BU, 0x00U, 0x00U, 0x08U, 0x22U, 0x00U, 0x04U, 0x27U, 0x00U, 0x00U, 0x00U, 0x18U });
}


// A DISCONNECT with a Reason Code and an empty property block (MQTT 5.0 section 3.14.2).
static std::vector<uint8> DisconnectWithReason(uint8 reason) {
	return Bytes({ 0xE0U, 0x02U, reason, 0x00U });
}


// The client that accepts four aliases from the server, with topics of up to 16 bytes. Its CONNECT carries the Topic Alias Maximum 4.
using InboundClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.TopicAliases(4U, 0U, 16U)
		.Clock<&SimulatedNowMs>();
}>;


// The client with no alias table: its CONNECT is the 5.0 CONNECT of before the module.
using PlainClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.Clock<&SimulatedNowMs>();
}>;


// The client that may send four aliases, with topics of up to 16 bytes. The server's maximum caps the usable ones.
using OutboundClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.TopicAliases(0U, 4U, 16U)
		.Clock<&SimulatedNowMs>();
}>;


// The client that may send two aliases, so that a third topic fills the table.
using SmallOutboundClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.TopicAliases(0U, 2U, 16U)
		.Clock<&SimulatedNowMs>();
}>;


// The client with QoS 1, for the PUBLISH at QoS 1 that defines and uses an alias.
using QualityOneAliasClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.TopicAliases(0U, 4U, 16U)
		.Clock<&SimulatedNowMs>();
}>;


// The client whose session the MemorySessionStore keeps across a close with Clean Start 0 and a Session Expiry Interval, for the resend after a reconnect.
using ResendClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>()
		.TopicAliases(0U, 4U, 16U)
		.Clock<&SimulatedNowMs>();
}>;


// The fields of the last PUBLISH that the server sent, as the catch-all handler records them.
struct CapturedMessage {
	bool called = false;
	std::string topic;
	std::string payload;
};


static CapturedMessage captured;


static void CaptureMessage(const InboundClient::Message& message) {
	captured.called = true;
	captured.topic = std::string(message.topic);
	captured.payload = std::string(message.payload.begin(), message.payload.end());
}


// The clock and the records start at zero.
static void ResetTest() {
	VhalSim::SetMs(0U);
	captured = CapturedMessage{};
}


// The CONNECT carries the Topic Alias Maximum 4 when the inbound table is built, byte for byte (section 3.1.2.11.5). The Maximum Packet Size comes first, then
// the Topic Alias Maximum, in the order of the CONNECT properties.
static void TestConnectCarriesTheTopicAliasMaximum() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(transport.written == ConnectWithTopicAliasMaximumFour());
}


// The client without the inbound table sends the CONNECT of before the module: no Topic Alias Maximum property (MQTT 5.0 section 3.1.2.11.5).
static void TestConnectOmitsTheTopicAliasMaximumWithoutTheModule() {
	ResetTest();
	FakeTransport transport;
	PlainClient client(transport);
	transport.Queue(Connack5Ok());

	PlainClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(transport.written == ConnectWithoutAliases());
}


// A PUBLISH with a topic and an alias sets the mapping, and the message carries its topic (section 3.3.2.3.4). Nothing is written back.
static void TestInboundTopicWithAliasSetsTheMapping() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::ok);
	VHAL_CHECK(captured.called);
	VHAL_CHECK(captured.topic == "a/b");
	VHAL_CHECK(captured.payload == "x");
	VHAL_CHECK(WrittenSince(transport, connected).empty());
}


// A PUBLISH with an empty topic and a known alias is delivered with the topic of the alias (section 3.3.2.3.4).
static void TestEmptyTopicWithAKnownAliasDeliversTheTopic() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::ok);

	captured = CapturedMessage{};
	transport.Queue(Bytes({ 0x30U, 0x07U, 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x01U, 'y' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::ok);
	VHAL_CHECK(captured.called);
	VHAL_CHECK(captured.topic == "a/b");
	VHAL_CHECK(captured.payload == "y");
	VHAL_CHECK(WrittenSince(transport, connected).empty());
}


// A PUBLISH with an empty topic and an alias that has no topic yet is a Protocol Error: the client sends DISCONNECT 0x82 and closes (section 3.3.4, rule 3a).
static void TestEmptyTopicWithAnUnknownAliasIsAProtocolError() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x07U, 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x02U, 'y' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::protocolError);
	VHAL_CHECK(!captured.called);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x82U));
}


// A Topic Alias of 0 is DISCONNECT 0x94 (Topic Alias invalid), which the receiver sends for an alias of 0 (section 3.3.4, rule 1). It closes with
// invalidParameter, the status that the reason code maps to.
static void TestAliasZeroIsDisconnectedWith0x94() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x00U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::invalidParameter);
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x94U));
}


// An alias above the Topic Alias Maximum that the client sent (4) is the same DISCONNECT 0x94, even with a topic (MQTT-3.3.2-10).
static void TestAliasAboveTheMaximumIsDisconnectedWith0x94() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x05U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::invalidParameter);
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x94U));
}


// A topic longer than the table entry (16 bytes) cannot be kept under its alias, so the client refuses it with DISCONNECT 0x97 (Quota exceeded), an
// implementation limit (section 2.4), and delivers nothing.
static void TestTopicLongerThanTheTableIsDisconnectedWith0x97() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x18U, 0x00U, 0x11U, 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 0x03U,
		0x23U, 0x00U, 0x01U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::outOfRange);
	VHAL_CHECK(!captured.called);
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x97U));
}


// The table is cleared on each connection (MQTT-3.3.2-7): an alias defined on the first connection is unknown on the second, so an empty topic with it is
// a Protocol Error.
static void TestTheTableIsClearedOnReconnect() {
	ResetTest();
	FakeTransport transport;
	InboundClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	InboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	transport.Queue(Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::ok);
	VHAL_CHECK(captured.topic == "a/b");
	VHAL_CHECK(client.Disconnect() == ResultStatus::ok);

	transport.Queue(Connack5Ok());
	std::size_t reconnected = transport.written.size();
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	transport.Queue(Bytes({ 0x30U, 0x07U, 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x01U, 'y' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::protocolError);
	VHAL_CHECK(WrittenSince(transport, reconnected) == Join({ ConnectWithTopicAliasMaximumFour(), DisconnectWithReason(0x82U) }));
}


// The first PUBLISH to a topic defines alias 1: the topic and the alias go out together (section 3.3.2.3.4). The second to the same topic sends the alias
// with an empty topic, and a second topic takes alias 2.
static void TestAliasesDefineThenUseOnTheSameConnection() {
	ResetTest();
	FakeTransport transport;
	OutboundClient client(transport);
	transport.Queue(Connack5WithTopicAliasMaximum(4U));

	OutboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	std::size_t first = transport.written.size();

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, first) == Bytes({ 0x30U, 0x07U, 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	std::size_t second = transport.written.size();

	VHAL_CHECK(client.Publish("c/d", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, second) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'c', '/', 'd', 0x03U, 0x23U, 0x00U, 0x02U, 'x' }));
}


// When the table is full, the least recently used alias is redefined with the new topic, and a topic in the table is used again. Topics a and c fill
// the two aliases, so e takes a's alias 1. Then c is used, so the least recently used entry is e's alias 1, and a takes it.
static void TestFullTableRedefinesTheLeastRecentlyUsedAlias() {
	ResetTest();
	FakeTransport transport;
	SmallOutboundClient client(transport);
	transport.Queue(Connack5WithTopicAliasMaximum(2U));

	SmallOutboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::vector<uint8> payload = Bytes({ 'x' });

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(client.Publish("c/d", SpanOf(payload)) == ResultStatus::ok);
	std::size_t beforeThird = transport.written.size();
	VHAL_CHECK(client.Publish("e/f", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, beforeThird) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'e', '/', 'f', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));

	std::size_t beforeFourth = transport.written.size();
	VHAL_CHECK(client.Publish("c/d", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, beforeFourth) == Bytes({ 0x30U, 0x07U, 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x02U, 'x' }));

	std::size_t beforeFifth = transport.written.size();
	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, beforeFifth) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
}


// The server's Topic Alias Maximum caps the usable aliases below the table's four: a third topic redefines alias 1, and never takes alias 3.
static void TestServerMaximumCapsTheUsableAliases() {
	ResetTest();
	FakeTransport transport;
	OutboundClient client(transport);
	transport.Queue(Connack5WithTopicAliasMaximum(2U));

	OutboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::vector<uint8> payload = Bytes({ 'x' });

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(client.Publish("c/d", SpanOf(payload)) == ResultStatus::ok);
	std::size_t beforeThird = transport.written.size();
	VHAL_CHECK(client.Publish("e/f", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, beforeThird) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'e', '/', 'f', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
}


// A server that sends no Topic Alias Maximum (or 0) takes no alias: every PUBLISH carries the full topic (MQTT-3.2.2-18).
static void TestServerMaximumZeroSendsNoAlias() {
	ResetTest();
	FakeTransport transport;
	OutboundClient client(transport);
	transport.Queue(Connack5Ok());

	OutboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x30U, 0x07U, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 'x' }));
	std::size_t first = transport.written.size();
	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, first) == Bytes({ 0x30U, 0x07U, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 'x' }));
}


// A topic longer than the table entries (16 bytes) is sent in full with no alias, and it takes no entry: the next short topic still defines alias 1.
static void TestTopicLongerThanTheEntriesIsSentWithoutAlias() {
	ResetTest();
	FakeTransport transport;
	OutboundClient client(transport);
	transport.Queue(Connack5WithTopicAliasMaximum(4U));

	OutboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	VHAL_CHECK(client.Publish("abcdefghijklmnopq", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x30U, 0x15U, 0x00U, 0x11U, 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
		'n', 'o', 'p', 'q', 0x00U, 'x' }));
	std::size_t afterLong = transport.written.size();

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, afterLong) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
}


// At QoS 1 the alias is defined in the PUBLISH after the packet identifier and before the payload, and the next one uses it with an empty topic.
static void TestQualityOneDefinesAndUsesTheAlias() {
	ResetTest();
	FakeTransport transport;
	QualityOneAliasClient client(transport);
	transport.Queue(Connack5WithTopicAliasMaximum(4U));

	QualityOneAliasClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	QualityOneAliasClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> first = client.Publish("a/b", SpanOf(payload), publishOptions);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(first.Value() == 1U);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x32U, 0x0CU, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 0x01U, 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	std::size_t afterFirst = transport.written.size();

	Result<uint16> second = client.Publish("a/b", SpanOf(payload), publishOptions);
	VHAL_CHECK(second.IsOk());
	VHAL_CHECK(second.Value() == 2U);
	VHAL_CHECK(WrittenSince(transport, afterFirst) == Bytes({ 0x32U, 0x09U, 0x00U, 0x00U, 0x00U, 0x02U, 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
}


// A PUBLISH whose head does not fit the server's Maximum Packet Size (24) with its alias is refused and sends nothing, and it records no alias: the topic of
// 16 bytes with its alias is 25 bytes. The short topic that fits defines alias 1, so the refused one took no entry.
static void TestAliasThatDoesNotFitTheServerPacketSizeIsNotRecorded() {
	ResetTest();
	FakeTransport transport;
	OutboundClient client(transport);
	transport.Queue(Connack5WithTopicAliasMaximumFourAndPacketSizeTwentyFour());

	OutboundClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	VHAL_CHECK(client.Publish("abcdefghijklmnop", SpanOf(payload)) == ResultStatus::bufferOverflow);
	VHAL_CHECK(WrittenSince(transport, connected).empty());

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
	std::size_t afterShort = transport.written.size();

	VHAL_CHECK(client.Publish("abcdefghijklmnop", SpanOf(payload)) == ResultStatus::bufferOverflow);
	VHAL_CHECK(WrittenSince(transport, afterShort).empty());
}


// The resend after a reconnect sends the full topic with no alias, byte for byte, with DUP set (section 4.4). The outbound table is empty on the new
// connection, so the first PUBLISH after it defines alias 1 again.
static void TestResendAfterReconnectSendsTheFullTopicWithNoAlias() {
	ResetTest();
	FakeTransport transport;
	ResendClient client(transport);
	transport.Queue(Connack5WithTopicAliasMaximum(4U));

	ResendClient::ConnectOptions options;
	options.clientIdentifier = "c";
	options.cleanSession = false;
	options.properties.sessionExpiryIntervalSeconds = 300U;
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::vector<uint8> firstConnect = WrittenSince(transport, 0U);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	ResendClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> first = client.Publish("a/b", SpanOf(payload), publishOptions);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(first.Value() == 1U);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x32U, 0x0CU, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 0x01U, 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));

	VHAL_CHECK(client.Disconnect() == ResultStatus::ok);
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 1U);

	transport.Queue(Connack5SessionPresentWithTopicAliasMaximum(4U));
	std::size_t reconnected = transport.written.size();
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, reconnected) == Join({ firstConnect, Bytes({ 0x3AU, 0x09U, 0x00U, 0x03U, 'a', '/', 'b', 0x00U, 0x01U, 0x00U,
		'x' }) }));
	std::size_t afterResend = transport.written.size();

	VHAL_CHECK(client.Publish("a/b", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, afterResend) == Bytes({ 0x30U, 0x0AU, 0x00U, 0x03U, 'a', '/', 'b', 0x03U, 0x23U, 0x00U, 0x01U, 'x' }));
}


int main() {
	TestConnectCarriesTheTopicAliasMaximum();
	TestConnectOmitsTheTopicAliasMaximumWithoutTheModule();
	TestInboundTopicWithAliasSetsTheMapping();
	TestEmptyTopicWithAKnownAliasDeliversTheTopic();
	TestEmptyTopicWithAnUnknownAliasIsAProtocolError();
	TestAliasZeroIsDisconnectedWith0x94();
	TestAliasAboveTheMaximumIsDisconnectedWith0x94();
	TestTopicLongerThanTheTableIsDisconnectedWith0x97();
	TestTheTableIsClearedOnReconnect();
	TestAliasesDefineThenUseOnTheSameConnection();
	TestFullTableRedefinesTheLeastRecentlyUsedAlias();
	TestServerMaximumCapsTheUsableAliases();
	TestServerMaximumZeroSendsNoAlias();
	TestTopicLongerThanTheEntriesIsSentWithoutAlias();
	TestQualityOneDefinesAndUsesTheAlias();
	TestAliasThatDoesNotFitTheServerPacketSizeIsNotRecorded();
	TestResendAfterReconnectSendsTheFullTopicWithNoAlias();
	return VhalCheck::Finish("TestClientVersion5TopicAlias");
}
