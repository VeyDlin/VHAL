// The MQTT 5.0 client's PUBLISH and SUBSCRIBE with properties, over FakeTransport and the simulated clock (MQTT 5.0 sections 3.3, 3.8, 3.11, 4.4 and
// 4.13). The PUBLISH properties at QoS 0, 1 and 2, byte for byte, and the refusals that send nothing; the resend after a reconnect with its properties
// kept, at QoS 1 and QoS 2; an inbound PUBLISH with every property, in order, and the malformed properties of the server; the SUBSCRIBE options byte for
// byte; the Subscription Identifier refused when the server does not take it, or out of range, or with No Local on a shared subscription; the resubscribe
// after a reconnect with the options; and the UNSUBACK reason codes.
#include "FakeTransport.h"
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Client.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/MemorySessionStore.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalSystem.h>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// The clock that the client reads: the low 32 bits of the simulated system clock (VhalSim::SetMs moves it).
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


// A CONNECT with the given flags, the given property block (its Property Length is its size), the Remaining Length, and the Client Identifier.
static std::vector<uint8> ConnectWithFlagsAndProperties(uint8 flags, std::initializer_list<uint8> properties, uint8 remainingLength,
	std::initializer_list<uint8> clientIdentifier) {
	std::vector<uint8> bytes = { 0x10U, remainingLength, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, flags, 0x00U, 0x3CU,
		static_cast<uint8>(properties.size()) };
	bytes.insert(bytes.end(), properties.begin(), properties.end());
	bytes.insert(bytes.end(), clientIdentifier.begin(), clientIdentifier.end());
	return bytes;
}


// The CONNECT of the default options of a 5.0 client: Clean Start 1, Keep Alive 60, the Client Identifier "c", and the Maximum Packet Size 256.
static std::vector<uint8> Connect5Default() {
	return Bytes({ 0x10U, 0x13U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x3CU, 0x05U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U,
		0x01U, 'c' });
}


// A CONNACK with Session Present 0, Reason Code 0 and no properties (MQTT 5.0 section 3.2).
static std::vector<uint8> Connack5Ok() {
	return Bytes({ 0x20U, 0x03U, 0x00U, 0x00U, 0x00U });
}


// A CONNACK with Session Present 1, Reason Code 0 and no properties.
static std::vector<uint8> Connack5SessionPresent() {
	return Bytes({ 0x20U, 0x03U, 0x01U, 0x00U, 0x00U });
}


// A CONNACK with Session Present 0, Reason Code 0 and the Subscription Identifiers Available property set to 0 (MQTT 5.0 section 3.2.2.3.12).
static std::vector<uint8> ConnackWithoutSubscriptionIdentifiers() {
	return Bytes({ 0x20U, 0x05U, 0x00U, 0x00U, 0x02U, 0x29U, 0x00U });
}


// A DISCONNECT with a Reason Code and an empty property block (MQTT 5.0 section 3.14.2).
static std::vector<uint8> DisconnectWithReason(uint8 reason) {
	return Bytes({ 0xE0U, 0x02U, reason, 0x00U });
}


// A SUBACK with the packet identifier, an empty property block and one Reason Code (MQTT 5.0 section 3.9.2).
static std::vector<uint8> SubackWithReason(uint16 identifier, uint8 reason) {
	return Bytes({ 0x90U, 0x04U, HighByte(identifier), LowByte(identifier), 0x00U, reason });
}


// An UNSUBACK with the packet identifier, an empty property block and one Reason Code (MQTT 5.0 section 3.11.2).
static std::vector<uint8> UnsubackWithReason(uint16 identifier, uint8 reason) {
	return Bytes({ 0xB0U, 0x04U, HighByte(identifier), LowByte(identifier), 0x00U, reason });
}


// The property block of the PUBLISH that the tests send: Payload Format Indicator 1, Message Expiry Interval 60, Content Type "t", Response Topic
// "r", Correlation Data 0x7F, and the User Property "k" with "v". The block is 26 bytes, in the order of MQTT 5.0 section 3.3.2.3.
static std::vector<uint8> OutboundPropertyBlock() {
	return Bytes({ 0x01U, 0x01U, 0x02U, 0x00U, 0x00U, 0x00U, 0x3CU, 0x08U, 0x00U, 0x01U, 'r', 0x09U, 0x00U, 0x01U, 0x7FU, 0x26U, 0x00U, 0x01U, 'k',
		0x00U, 0x01U, 'v', 0x03U, 0x00U, 0x01U, 't' });
}


// A PUBLISH from the client with the QoS of the header byte, on topic "a", with the packet identifier (when the QoS is above 0), the property block of
// OutboundPropertyBlock and the payload "x". The Remaining Length is 33 at QoS 1 and 2 and 31 at QoS 0.
static std::vector<uint8> OutboundPublish(uint8 header, uint16 identifier, bool hasIdentifier) {
	std::vector<uint8> bytes = { header, static_cast<uint8>(hasIdentifier ? 0x21U : 0x1FU), 0x00U, 0x01U, 'a' };
	if (hasIdentifier) {
		bytes.push_back(HighByte(identifier));
		bytes.push_back(LowByte(identifier));
	}

	bytes.push_back(0x1AU);
	std::vector<uint8> block = OutboundPropertyBlock();
	bytes.insert(bytes.end(), block.begin(), block.end());
	bytes.push_back('x');
	return bytes;
}


// The client with QoS 2 and four subscriptions, for the PUBLISH and SUBSCRIBE tests.
using PublishClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Clock<&SimulatedNowMs>();
}>;


// The client with QoS 2 and the MemorySessionStore, which keeps the session on a Clean Start 0 with a Session Expiry Interval.
using ResendClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>()
		.Clock<&SimulatedNowMs>();
}>;


// The client with subscriptions and the reconnect module, for the resubscribe after a reconnect.
using ReconnectClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.Subscriptions(4U, 64U)
		.Reconnect(1000U, 8000U)
		.Clock<&SimulatedNowMs>();
}>;


// The client with a Maximum Packet Size of 64, so the buffer holds the head of a PUBLISH but not its payload, and the MemorySessionStore that holds a
// property block and a payload of 128 bytes together. The Receive Maximum is 4 (QoS 2 is built).
using StreamClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.MaxPacketSize(64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 128U>>()
		.Clock<&SimulatedNowMs>();
}>;


// The fields of the last PUBLISH that the server sent, as the catch-all handler records them.
struct CapturedMessage {
	bool called = false;
	std::string topic;
	std::string payload;
	std::optional<uint8> payloadFormatIndicator;
	std::optional<uint32> messageExpiryIntervalSeconds;
	std::optional<std::string> contentType;
	std::optional<std::string> responseTopic;
	std::optional<std::vector<uint8>> correlationData;
	std::vector<std::string> userProperties;
	std::vector<uint32> subscriptionIdentifiers;
};


static CapturedMessage captured;


static void CaptureMessage(const PublishClient::Message& message) {
	captured.called = true;
	captured.topic = std::string(message.topic);
	captured.payload = std::string(message.payload.begin(), message.payload.end());
	captured.payloadFormatIndicator = message.properties.payloadFormatIndicator;
	captured.messageExpiryIntervalSeconds = message.properties.messageExpiryIntervalSeconds;
	if (message.properties.contentType.has_value()) {
		captured.contentType = std::string(*message.properties.contentType);
	}

	if (message.properties.responseTopic.has_value()) {
		captured.responseTopic = std::string(*message.properties.responseTopic);
	}

	if (message.properties.correlationData.has_value()) {
		std::span<const uint8> data = *message.properties.correlationData;
		captured.correlationData = std::vector<uint8>(data.begin(), data.end());
	}

	Mqtt::Version5::PropertyCursor cursor = message.properties.userProperties.GetCursor();
	Mqtt::Version5::PropertyEntry entry;
	while (cursor.Next(entry)) {
		Result<Mqtt::Version5::StringPair> pair = entry.AsStringPair();
		if (pair.IsOk()) {
			captured.userProperties.push_back(std::string(pair.Value().name) + "=" + std::string(pair.Value().value));
		}
	}

	for (uint32 identifier : message.properties.subscriptionIdentifiers) {
		captured.subscriptionIdentifiers.push_back(identifier);
	}
}


static void IgnoreMessage(const PublishClient::Message& message) {
	(void)message;
}


static void IgnoreReconnectMessage(const ReconnectClient::Message& message) {
	(void)message;
}


// The clock and the records start at zero.
static void ResetTest() {
	VhalSim::SetMs(0U);
	captured = CapturedMessage{};
}


// A QoS 0 PUBLISH with QoS 0 writes the topic, the property length and the block, then the payload, with no packet identifier (MQTT 5.0 section 3.3.2.3).
static void TestQualityZeroPublishEncodesEveryPublishProperty() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	std::vector<uint8> payload = Bytes({ 'x' });
	std::array<Mqtt::Version5::StringPair, 1> pairs = { Mqtt::Version5::StringPair{ "k", "v" } };
	std::vector<uint8> correlation = Bytes({ 0x7FU });
	PublishClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtMostOnce;
	publishOptions.properties.payloadFormatIndicator = 1U;
	publishOptions.properties.messageExpiryIntervalSeconds = 60U;
	publishOptions.properties.contentType = "t";
	publishOptions.properties.responseTopic = "r";
	publishOptions.properties.correlationData = SpanOf(correlation);
	publishOptions.properties.userProperties = pairs;

	VHAL_CHECK(client.Publish("a", SpanOf(payload), publishOptions).IsOk());
	VHAL_CHECK(WrittenSince(transport, connected) == OutboundPublish(0x30U, 0U, false));
}


// At QoS 1 and QoS 2 the packet identifier comes after the topic, and the properties follow it. The identifiers are taken in order, 1 and then 2.
static void TestQualityOneAndTwoPublishEncodeTheIdentifierBeforeTheProperties() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	std::vector<uint8> payload = Bytes({ 'x' });
	std::array<Mqtt::Version5::StringPair, 1> pairs = { Mqtt::Version5::StringPair{ "k", "v" } };
	std::vector<uint8> correlation = Bytes({ 0x7FU });
	PublishClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	publishOptions.properties.payloadFormatIndicator = 1U;
	publishOptions.properties.messageExpiryIntervalSeconds = 60U;
	publishOptions.properties.contentType = "t";
	publishOptions.properties.responseTopic = "r";
	publishOptions.properties.correlationData = SpanOf(correlation);
	publishOptions.properties.userProperties = pairs;

	VHAL_CHECK(client.Publish("a", SpanOf(payload), publishOptions).IsOk());
	VHAL_CHECK(WrittenSince(transport, connected) == OutboundPublish(0x32U, 1U, true));
	std::size_t afterOne = transport.written.size();

	publishOptions.quality = Mqtt::QualityOfService::ExactlyOnce;
	VHAL_CHECK(client.Publish("a", SpanOf(payload), publishOptions).IsOk());
	VHAL_CHECK(WrittenSince(transport, afterOne) == OutboundPublish(0x34U, 2U, true));
}


// A PUBLISH whose properties are refused sends nothing, stores nothing, and takes no packet identifier: the next PUBLISH at QoS 1 is 1. The refusals
// are a Payload Format Indicator above 1 and a Response Topic with a wildcard (MQTT 5.0 sections 3.3.2.3.2 and 3.3.2.3.5).
static void TestRefusedPublishPropertiesSendNothing() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	PublishClient::PublishOptions badIndicator;
	badIndicator.quality = Mqtt::QualityOfService::AtLeastOnce;
	badIndicator.properties.payloadFormatIndicator = 2U;
	Result<uint16> refusedIndicator = client.Publish("a", SpanOf(payload), badIndicator);
	VHAL_CHECK(refusedIndicator.IsErr() && refusedIndicator.Error() == ResultStatus::invalidParameter);

	PublishClient::PublishOptions wildcardTopic;
	wildcardTopic.quality = Mqtt::QualityOfService::AtLeastOnce;
	wildcardTopic.properties.responseTopic = "a/+";
	Result<uint16> refusedTopic = client.Publish("a", SpanOf(payload), wildcardTopic);
	VHAL_CHECK(refusedTopic.IsErr() && refusedTopic.Error() == ResultStatus::invalidParameter);
	VHAL_CHECK(transport.written.size() == connected);

	PublishClient::PublishOptions plain;
	plain.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> first = client.Publish("a", SpanOf(payload), plain);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(first.Value() == 1U);
}


// The QoS 1 and QoS 2 PUBLISH with their properties are kept in the session store, and after a reconnect with Session Present 1 they are resent in
// order with the DUP flag set and the same identifiers and properties (MQTT 5.0 section 4.4, MQTT-4.4.0-1 and MQTT-4.4.0-2).
static void TestResendAfterReconnectKeepsTheProperties() {
	ResetTest();
	FakeTransport transport;
	ResendClient client(transport);
	transport.Queue(Connack5Ok());

	ResendClient::ConnectOptions options;
	options.clientIdentifier = "c";
	options.cleanSession = false;
	options.properties.sessionExpiryIntervalSeconds = 300U;
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(transport.written == ConnectWithFlagsAndProperties(0x00U, { 0x11U, 0x00U, 0x00U, 0x01U, 0x2CU, 0x21U, 0x00U, 0x04U, 0x27U, 0x00U,
		0x00U, 0x01U, 0x00U }, 0x1BU, { 0x00U, 0x01U, 'c' }));

	std::vector<uint8> payload = Bytes({ 'x' });
	std::array<Mqtt::Version5::StringPair, 1> pairs = { Mqtt::Version5::StringPair{ "k", "v" } };
	std::vector<uint8> correlation = Bytes({ 0x7FU });
	ResendClient::PublishOptions publishOptions;
	publishOptions.properties.payloadFormatIndicator = 1U;
	publishOptions.properties.messageExpiryIntervalSeconds = 60U;
	publishOptions.properties.contentType = "t";
	publishOptions.properties.responseTopic = "r";
	publishOptions.properties.correlationData = SpanOf(correlation);
	publishOptions.properties.userProperties = pairs;

	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> first = client.Publish("a", SpanOf(payload), publishOptions);
	VHAL_CHECK(first.IsOk());
	VHAL_CHECK(first.Value() == 1U);

	publishOptions.quality = Mqtt::QualityOfService::ExactlyOnce;
	Result<uint16> second = client.Publish("a", SpanOf(payload), publishOptions);
	VHAL_CHECK(second.IsOk());
	VHAL_CHECK(second.Value() == 2U);

	VHAL_CHECK(client.Disconnect() == ResultStatus::ok);
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 2U);

	transport.Queue(Connack5SessionPresent());
	std::size_t reconnected = transport.written.size();
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, reconnected) == Join({ ConnectWithFlagsAndProperties(0x00U, { 0x11U, 0x00U, 0x00U, 0x01U, 0x2CU, 0x21U, 0x00U,
		0x04U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U }, 0x1BU, { 0x00U, 0x01U, 'c' }), OutboundPublish(0x3AU, 1U, true), OutboundPublish(0x3CU, 2U, true) }));
}


// The PUBLISH of the server with every property: the Payload Format Indicator, the Message Expiry Interval, the Content Type, the Response Topic, the
// Correlation Data, two User Properties in their order, and two Subscription Identifiers (MQTT 5.0 section 3.3.2.3). The handler gets each of them.
static void TestInboundPublishCarriesEveryPropertyInOrder() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);

	transport.Queue(Bytes({ 0x30U, 0x2CU, 0x00U, 0x01U, 't', 0x27U, 0x01U, 0x01U, 0x02U, 0x00U, 0x00U, 0x0EU, 0x10U, 0x08U, 0x00U, 0x02U, 'r', 't',
		0x09U, 0x00U, 0x01U, 0x7FU, 0x26U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, '1', 0x26U, 0x00U, 0x01U, 'b', 0x00U, 0x01U, '2', 0x0BU, 0x05U, 0x0BU,
		0xACU, 0x02U, 0x03U, 0x00U, 0x01U, 'j', 'x' }));
	VHAL_CHECK(client.Poll(0U) == ResultStatus::ok);

	VHAL_CHECK(captured.called);
	VHAL_CHECK(captured.topic == "t");
	VHAL_CHECK(captured.payload == "x");
	VHAL_CHECK(captured.payloadFormatIndicator.has_value() && *captured.payloadFormatIndicator == 1U);
	VHAL_CHECK(captured.messageExpiryIntervalSeconds.has_value() && *captured.messageExpiryIntervalSeconds == 3600U);
	VHAL_CHECK(captured.contentType.has_value() && *captured.contentType == "j");
	VHAL_CHECK(captured.responseTopic.has_value() && *captured.responseTopic == "rt");
	VHAL_CHECK(captured.correlationData.has_value() && *captured.correlationData == Bytes({ 0x7FU }));
	VHAL_CHECK(captured.userProperties == std::vector<std::string>({ "a=1", "b=2" }));
	VHAL_CHECK(captured.subscriptionIdentifiers == std::vector<uint32>({ 5U, 300U }));
}


// A property block that runs past the end of the packet is a Malformed Packet: the client sends a DISCONNECT with 0x81 and closes, and the handler
// does not run (MQTT 5.0 sections 3.3.2.3 and 4.13.1).
static void TestMalformedInboundPropertyIsAnsweredWith0x81() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x08U, 0x00U, 0x01U, 't', 0x05U, 0x01U, 0x01U, 0x02U, 0x00U }));
	client.Poll(0U);
	VHAL_CHECK(!captured.called);
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x81U));
	VHAL_CHECK(!client.IsConnected());
}


// A Payload Format Indicator twice in one PUBLISH is a Protocol Error, since the property may come only once (MQTT 5.0 section 3.3.2.3.2 and
// section 4.13.2): the DISCONNECT has 0x82, and the handler does not run.
static void TestDuplicatePayloadFormatIndicatorIsAProtocolError() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	client.SetMessageHandler(&CaptureMessage);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0x08U, 0x00U, 0x01U, 't', 0x04U, 0x01U, 0x01U, 0x01U, 0x01U }));
	client.Poll(0U);
	VHAL_CHECK(!captured.called);
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x82U));
}


// The SUBSCRIBE with every option: QoS 1, No Local, Retain As Published, Retain Handling 2, a Subscription Identifier 7 and a User Property. The options
// byte is 0x2D (MQTT 5.0 section 3.8.3.1), and the identifier and the user property come before the filter (section 3.8.2.1).
static void TestSubscribeOptionsEncodeByteForByte() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	std::array<Mqtt::Version5::StringPair, 1> pairs = { Mqtt::Version5::StringPair{ "k", "v" } };
	PublishClient::SubscribeOptions subscribeOptions;
	subscribeOptions.noLocal = true;
	subscribeOptions.retainAsPublished = true;
	subscribeOptions.retainHandling = Mqtt::Version5::RetainHandling::DoNotSend;
	subscribeOptions.subscriptionIdentifier = 7U;
	subscribeOptions.userProperties = pairs;

	transport.Queue(SubackWithReason(1U, 0x01U));
	VHAL_CHECK(client.Subscribe("a", &IgnoreMessage, Mqtt::QualityOfService::AtLeastOnce, subscribeOptions) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x82U, 0x10U, 0x00U, 0x01U, 0x09U, 0x0BU, 0x07U, 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U,
		'v', 0x00U, 0x01U, 'a', 0x2DU }));
}


// A Subscription Identifier is refused with notSupported when the server's CONNACK says it has none, and nothing is sent (MQTT 5.0 section 3.2.2.3.12
// and section 4.13, a SUBSCRIBE with the identifier would be a Protocol Error).
static void TestSubscriptionIdentifierRefusedWhenTheServerHasNone() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	transport.Queue(ConnackWithoutSubscriptionIdentifiers());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	PublishClient::SubscribeOptions subscribeOptions;
	subscribeOptions.subscriptionIdentifier = 1U;
	VHAL_CHECK(client.Subscribe("a", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce, subscribeOptions) == ResultStatus::notSupported);
	VHAL_CHECK(transport.written.size() == connected);
}


// The SUBSCRIBE options that are refused before anything is sent: a Subscription Identifier of 0 or above 268,435,455, and No Local on a shared
// subscription (MQTT 5.0 sections 3.8.2.1.2 and 3.8.3.1, MQTT-3.8.3-4). A refused SUBSCRIBE takes no packet identifier, so the next one is 1.
static void TestSubscribeOptionsRefusedBeforeSending() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	PublishClient::SubscribeOptions zeroIdentifier;
	zeroIdentifier.subscriptionIdentifier = 0U;
	VHAL_CHECK(client.Subscribe("a", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce, zeroIdentifier) == ResultStatus::invalidParameter);

	PublishClient::SubscribeOptions tooLargeIdentifier;
	tooLargeIdentifier.subscriptionIdentifier = 268435456U;
	VHAL_CHECK(client.Subscribe("a", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce, tooLargeIdentifier) == ResultStatus::invalidParameter);

	PublishClient::SubscribeOptions sharedNoLocal;
	sharedNoLocal.noLocal = true;
	VHAL_CHECK(client.Subscribe("$share/g/a", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce, sharedNoLocal) == ResultStatus::invalidParameter);
	VHAL_CHECK(transport.written.size() == connected);

	transport.Queue(SubackWithReason(1U, 0x00U));
	PublishClient::SubscribeOptions plain;
	VHAL_CHECK(client.Subscribe("a", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce, plain) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x82U, 0x07U, 0x00U, 0x01U, 0x00U, 0x00U, 0x01U, 'a', 0x00U }));
}


// After a reconnect with Session Present 0 the subscription is sent again with the options it was made with, the Subscription Identifier included
// (MQTT 5.0 section 4.1 and section 3.8). The resubscribe takes the next packet identifier, and its SUBACK is awaited.
static void TestResubscribeAfterReconnectSendsTheOptionsAgain() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	ReconnectClient client(transport);
	transport.Queue(Connack5Ok());

	ReconnectClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);

	transport.Queue(SubackWithReason(1U, 0x00U));
	ReconnectClient::SubscribeOptions subscribeOptions;
	subscribeOptions.retainAsPublished = true;
	subscribeOptions.subscriptionIdentifier = 9U;
	std::size_t subscribed = transport.written.size();
	VHAL_CHECK(client.Subscribe("a", &IgnoreReconnectMessage, Mqtt::QualityOfService::AtMostOnce, subscribeOptions) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, subscribed) == Bytes({ 0x82U, 0x09U, 0x00U, 0x01U, 0x02U, 0x0BU, 0x09U, 0x00U, 0x01U, 'a', 0x08U }));

	transport.CloseFromPeer();
	VHAL_CHECK(client.Poll(0U) == ResultStatus::noConnection);
	transport.peerClosed = false;
	transport.Queue(Connack5Ok());
	transport.Queue(SubackWithReason(2U, 0x00U));

	std::size_t position = transport.written.size();
	VHAL_CHECK(client.Poll(1000U) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, position) == Join({ Connect5Default(), Bytes({ 0x82U, 0x09U, 0x00U, 0x02U, 0x02U, 0x0BU, 0x09U, 0x00U, 0x01U,
		'a', 0x08U }) }));
}


// An UNSUBACK with a success code frees the subscription, and one with 0x80 (could not be completed) keeps it and returns nack with the code kept,
// since the server may still hold the subscription (MQTT 5.0 sections 3.11.3 and Table 3-9). A kept subscription is resubscribed in its slot.
static void TestUnsubackReasonCodes() {
	ResetTest();
	FakeTransport transport;
	PublishClient client(transport);
	transport.Queue(Connack5Ok());

	PublishClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(SubackWithReason(1U, 0x00U));
	VHAL_CHECK(client.Subscribe("a", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	transport.Queue(UnsubackWithReason(2U, 0x00U));
	VHAL_CHECK(client.Unsubscribe("a") == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x82U, 0x07U, 0x00U, 0x01U, 0x00U, 0x00U, 0x01U, 'a', 0x00U, 0xA2U, 0x06U, 0x00U, 0x02U,
		0x00U, 0x00U, 0x01U, 'a' }));

	std::size_t afterFirst = transport.written.size();
	transport.Queue(SubackWithReason(3U, 0x00U));
	VHAL_CHECK(client.Subscribe("b", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	transport.Queue(UnsubackWithReason(4U, 0x80U));
	VHAL_CHECK(client.Unsubscribe("b") == ResultStatus::nack);
	VHAL_CHECK(client.GetLastReasonCode() == Mqtt::Version5::ReasonCode::UnspecifiedError);
	VHAL_CHECK(WrittenSince(transport, afterFirst) == Join({ Bytes({ 0x82U, 0x07U, 0x00U, 0x03U, 0x00U, 0x00U, 0x01U, 'b', 0x00U }),
		Bytes({ 0xA2U, 0x06U, 0x00U, 0x04U, 0x00U, 0x00U, 0x01U, 'b' }) }));

	std::size_t afterRefused = transport.written.size();
	transport.Queue(SubackWithReason(5U, 0x00U));
	VHAL_CHECK(client.Subscribe("b", &IgnoreMessage, Mqtt::QualityOfService::AtMostOnce) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, afterRefused) == Bytes({ 0x82U, 0x07U, 0x00U, 0x05U, 0x00U, 0x00U, 0x01U, 'b', 0x00U }));
}


// The bytes that a PUBLISH at QoS 1 or 2 sends before its payload, on topic "a", with the property block of OutboundPropertyBlock and a payload of
// payloadSize bytes: the fixed header, the Remaining Length (which counts the payload), the topic, the identifier, the property length and the block.
static std::vector<uint8> OutboundHead(uint8 header, uint16 identifier, std::size_t payloadSize) {
	const std::vector<uint8> block = OutboundPropertyBlock();
	std::size_t remaining = 3U + 2U + 1U + block.size() + payloadSize;
	std::vector<uint8> bytes = { header };
	do {
		uint8 digit = static_cast<uint8>(remaining % 128U);
		remaining /= 128U;
		if (remaining > 0U) {
			digit = static_cast<uint8>(digit | 0x80U);
		}

		bytes.push_back(digit);
	} while (remaining > 0U);

	bytes.insert(bytes.end(), { 0x00U, 0x01U, 'a', HighByte(identifier), LowByte(identifier), static_cast<uint8>(block.size()) });
	bytes.insert(bytes.end(), block.begin(), block.end());
	return bytes;
}


// The CONNECT of StreamClient with Clean Start 0, a Session Expiry Interval of 300, the Receive Maximum 4 and the Maximum Packet Size 64.
static std::vector<uint8> StreamConnect() {
	return ConnectWithFlagsAndProperties(0x00U, { 0x11U, 0x00U, 0x00U, 0x01U, 0x2CU, 0x21U, 0x00U, 0x04U, 0x27U, 0x00U, 0x00U, 0x00U, 0x40U }, 0x1BU,
		{ 0x00U, 0x01U, 'c' });
}


// A payload of 100 bytes, larger than the buffer of 64, is streamed after the head: the head is sent from the buffer and the payload after it, the
// stored payload is the property block and then the payload (so the store holds 126 bytes), and a resend after the reconnect sends the head with DUP
// set and the same payload (MQTT 5.0 sections 3.3 and 4.4, and the streaming of the 3.1.1 PUBLISH).
static void TestLargePayloadIsStreamedAfterTheHeadAndResent() {
	ResetTest();
	FakeTransport transport;
	StreamClient client(transport);
	transport.Queue(Connack5Ok());

	StreamClient::ConnectOptions options;
	options.clientIdentifier = "c";
	options.cleanSession = false;
	options.properties.sessionExpiryIntervalSeconds = 300U;
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(transport.written == StreamConnect());

	std::vector<uint8> payload(100U);
	for (std::size_t index = 0U; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index);
	}

	std::array<Mqtt::Version5::StringPair, 1> pairs = { Mqtt::Version5::StringPair{ "k", "v" } };
	std::vector<uint8> correlation = Bytes({ 0x7FU });
	StreamClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	publishOptions.properties.payloadFormatIndicator = 1U;
	publishOptions.properties.messageExpiryIntervalSeconds = 60U;
	publishOptions.properties.contentType = "t";
	publishOptions.properties.responseTopic = "r";
	publishOptions.properties.correlationData = SpanOf(correlation);
	publishOptions.properties.userProperties = pairs;

	std::size_t connected = transport.written.size();
	Result<uint16> published = client.Publish("a", SpanOf(payload), publishOptions);
	VHAL_CHECK(published.IsOk());
	VHAL_CHECK(published.Value() == 1U);
	VHAL_CHECK(WrittenSince(transport, connected) == Join({ OutboundHead(0x32U, 1U, payload.size()), payload }));
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 1U);
	// The stored payload is the Property Length (one byte for this block), the block, and the payload.
	VHAL_CHECK(client.GetSessionStore().GetOutbound(0U).payload.size() == 1U + OutboundPropertyBlock().size() + payload.size());

	VHAL_CHECK(client.Disconnect() == ResultStatus::ok);
	transport.Queue(Connack5SessionPresent());
	std::size_t reconnected = transport.written.size();
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, reconnected) == Join({ StreamConnect(), OutboundHead(0x3AU, 1U, payload.size()), payload }));
}


// The whole packet of a streamed PUBLISH must fit the server's Maximum Packet Size: the head alone fits the buffer, but a 135-byte packet is above
// the server's 80, so it returns bufferOverflow, sends nothing, takes no packet identifier, and the next PUBLISH is 1 (MQTT 5.0 section 3.1.2.11.4).
static void TestStreamedPublishIsRefusedAboveTheServerMaximumPacketSize() {
	ResetTest();
	FakeTransport transport;
	StreamClient client(transport);
	transport.Queue(Bytes({ 0x20U, 0x08U, 0x00U, 0x00U, 0x05U, 0x27U, 0x00U, 0x00U, 0x00U, 0x50U }));

	StreamClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	std::vector<uint8> payload(100U, 0x55U);
	StreamClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> refused = client.Publish("a", SpanOf(payload), publishOptions);
	VHAL_CHECK(refused.IsErr());
	VHAL_CHECK(refused.Error() == ResultStatus::bufferOverflow);
	VHAL_CHECK(WrittenSince(transport, connected).empty());
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 0U);

	std::vector<uint8> small = Bytes({ 'x' });
	Result<uint16> next = client.Publish("a", SpanOf(small), publishOptions);
	VHAL_CHECK(next.IsOk());
	VHAL_CHECK(next.Value() == 1U);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x32U, 0x07U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, 0x00U, 'x' }));
}


int main() {
	TestQualityZeroPublishEncodesEveryPublishProperty();
	TestQualityOneAndTwoPublishEncodeTheIdentifierBeforeTheProperties();
	TestRefusedPublishPropertiesSendNothing();
	TestResendAfterReconnectKeepsTheProperties();
	TestInboundPublishCarriesEveryPropertyInOrder();
	TestMalformedInboundPropertyIsAnsweredWith0x81();
	TestDuplicatePayloadFormatIndicatorIsAProtocolError();
	TestSubscribeOptionsEncodeByteForByte();
	TestSubscriptionIdentifierRefusedWhenTheServerHasNone();
	TestSubscribeOptionsRefusedBeforeSending();
	TestResubscribeAfterReconnectSendsTheOptionsAgain();
	TestUnsubackReasonCodes();
	TestLargePayloadIsStreamedAfterTheHeadAndResent();
	TestStreamedPublishIsRefusedAboveTheServerMaximumPacketSize();
	return VhalCheck::Finish("TestClientVersion5Publish");
}
