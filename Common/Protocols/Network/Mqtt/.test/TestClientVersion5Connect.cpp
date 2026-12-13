// The MQTT 5.0 client over FakeTransport and the simulated system clock (MQTT 5.0 sections 3.1, 3.2, 3.3, 3.5, 3.8, 3.9, 3.14, 4.3, 4.9 and 4.13).
// The CONNECT with its properties and its Will Properties, byte for byte; each CONNACK property that the client honors; the Assigned Client Identifier
// that the reconnect uses, and the one too long for the buffer; a CONNACK refusal; a server DISCONNECT; the client's DISCONNECT with and without a
// reason; the receive maximum, the packet size and a malformed packet of the server; the QoS 1 and QoS 2 outcomes with a failure code; the SUBACK codes;
// the session expiry of 0 and of more than 0; the basic QoS 0, 1 and 2 flows; and the limits that the client enforces on what it sends.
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
#include <iterator>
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


// The CONNECT of the default options of a 5.0 client without QoS: Clean Start 1, Keep Alive 60, the Client Identifier "c", and the Maximum Packet
// Size of the buffer, 256 (MQTT 5.0 section 3.1.2.11.4). The properties are 5 bytes, and the packet is 21 bytes.
static std::vector<uint8> Connect5Default() {
	return Bytes({ 0x10U, 0x13U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x3CU, 0x05U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U,
		0x01U, 'c' });
}


// The same CONNECT with Clean Start 0 and the Session Expiry Interval of the client's properties, given as a whole property block.
static std::vector<uint8> ConnectWithFlagsAndProperties(uint8 flags, std::initializer_list<uint8> properties, uint8 remainingLength,
	std::initializer_list<uint8> clientIdentifier) {
	std::vector<uint8> bytes = { 0x10U, remainingLength, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, flags, 0x00U, 0x3CU,
		static_cast<uint8>(properties.size()) };
	bytes.insert(bytes.end(), properties.begin(), properties.end());
	bytes.insert(bytes.end(), clientIdentifier.begin(), clientIdentifier.end());
	return bytes;
}


// A CONNACK with Session Present 0, Reason Code 0 and no properties (MQTT 5.0 section 3.2).
static std::vector<uint8> Connack5Ok() {
	return Bytes({ 0x20U, 0x03U, 0x00U, 0x00U, 0x00U });
}


// A CONNACK with Session Present 1, Reason Code 0 and no properties.
static std::vector<uint8> Connack5SessionPresent() {
	return Bytes({ 0x20U, 0x03U, 0x01U, 0x00U, 0x00U });
}


// A DISCONNECT in its short form, Normal disconnection with no properties (MQTT 5.0 section 3.14.2.1).
static std::vector<uint8> DisconnectShort() {
	return Bytes({ 0xE0U, 0x00U });
}


// A DISCONNECT with a Reason Code and an empty property block (MQTT 5.0 section 3.14.2).
static std::vector<uint8> DisconnectWithReason(uint8 reason) {
	return Bytes({ 0xE0U, 0x02U, reason, 0x00U });
}


// A PUBACK with the Packet Identifier and a Reason Code, and no properties (MQTT 5.0 section 3.4.2).
static std::vector<uint8> PubackWithReason(uint16 identifier, uint8 reason) {
	return Bytes({ 0x40U, 0x03U, HighByte(identifier), LowByte(identifier), reason });
}


// A PUBREC with the Packet Identifier and a Reason Code, and no properties (MQTT 5.0 section 3.5.2).
static std::vector<uint8> PubrecWithReason(uint16 identifier, uint8 reason) {
	return Bytes({ 0x50U, 0x03U, HighByte(identifier), LowByte(identifier), reason });
}


// A PUBLISH at QoS 1 on topic "a" with the payload "x" and an empty property block (MQTT 5.0 section 3.3).
static std::vector<uint8> PublishQualityOne(uint16 identifier) {
	return Bytes({ 0x32U, 0x07U, 0x00U, 0x01U, 'a', HighByte(identifier), LowByte(identifier), 0x00U, 'x' });
}


// A PUBLISH at QoS 2 on topic "a" with the payload "x" and an empty property block.
static std::vector<uint8> PublishQualityTwo(uint16 identifier) {
	return Bytes({ 0x34U, 0x07U, 0x00U, 0x01U, 'a', HighByte(identifier), LowByte(identifier), 0x00U, 'x' });
}


// A SUBSCRIBE with one filter at QoS 0 and an empty property block (MQTT 5.0 section 3.8).
static std::vector<uint8> SubscribeAtMostOnce(uint16 identifier, uint8 filterLetter) {
	return Bytes({ 0x82U, 0x07U, HighByte(identifier), LowByte(identifier), 0x00U, 0x00U, 0x01U, filterLetter, 0x00U });
}


// A SUBACK with the packet identifier, an empty property block and one Reason Code (MQTT 5.0 section 3.9.2).
static std::vector<uint8> SubackWithReason(uint16 identifier, uint8 reason) {
	return Bytes({ 0x90U, 0x04U, HighByte(identifier), LowByte(identifier), 0x00U, reason });
}


// The events and deliveries that the tests record.
struct DeliveryRecord {
	uint16 identifier = 0U;
	ResultStatus status = ResultStatus::ok;
};


static std::vector<DeliveryRecord> deliveries;


static void RecordDelivery(uint16 identifier, ResultStatus status) {
	DeliveryRecord record;
	record.identifier = identifier;
	record.status = status;
	deliveries.push_back(record);
}


// The clock of the tests and the records start at zero.
static void ResetTest() {
	VhalSim::SetMs(0U);
	deliveries.clear();
}


// The MQTT 5.0 client without QoS: the properties of CONNECT and the CONNACK, the DISCONNECT, and the packets that are not QoS.
using Plain5Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().Clock<&SimulatedNowMs>();
}>;


// The MQTT 5.0 client with QoS 2 (and so QoS 1) and four subscriptions, in-flight 4 and the inbound table of 4 (Receive Maximum 4).
using Qos5Client = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.Subscriptions(4U, 64U)
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 4U)
		.Clock<&SimulatedNowMs>();
}>;


// The same with an in-flight count of 1, so the inbound table holds one QoS 2 identifier and the Receive Maximum is 1.
using OneSlotClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.QualityOfService(Mqtt::QualityOfService::ExactlyOnce, 1U)
		.Clock<&SimulatedNowMs>();
}>;


// QoS 1 with the RAM store that keeps the session, for the session expiry tests.
using StoreClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.QualityOfService(Mqtt::QualityOfService::AtLeastOnce, 4U)
		.SessionStore<Mqtt::MemorySessionStore<4U, 4U, 32U, 64U>>()
		.Clock<&SimulatedNowMs>();
}>;


// The reconnect module with the Assigned Client Identifier copied into a buffer of 8 bytes.
using ReconnectClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder()
		.Version5()
		.Transport<FakeTransport>()
		.Reconnect(1000U, 8000U)
		.AssignedIdentifierLength(8U)
		.Clock<&SimulatedNowMs>();
}>;


// The same with a buffer of 4 bytes, shorter than the identifier that the server assigns in the tests.
using ShortIdentifierClient = Mqtt::Client<+[] {
	return Mqtt::ClientBuilder().Version5().Transport<FakeTransport>().AssignedIdentifierLength(4U).Clock<&SimulatedNowMs>();
}>;


static void IgnoreMessage(const Qos5Client::Message& message) {
	(void)message;
}


// The CONNECT with every property that the client sets, and a Will with its Will Properties (MQTT 5.0 sections 3.1.2.11 and 3.1.3.2). Session
// Expiry 300, Request Problem Information 0, Request Response Information 1, one user property in the CONNECT and one in the Will, the Will Delay
// Interval 10, the Maximum Packet Size of the buffer, Clean Start 1, Keep Alive 60, the Will QoS 0 and not retained. 54 bytes of Remaining Length.
static void TestConnectEncodesEveryPropertyAndTheWill() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Connack5Ok());

	std::array<Plain5Client::UserProperty, 1> userProperties{ Plain5Client::UserProperty{ "k", "v" } };
	std::array<Mqtt::Version5::StringPair, 1> willUserProperties{ Mqtt::Version5::StringPair{ "w", "x" } };
	std::array<uint8, 1> willPayload{ 'w' };
	Mqtt::Version5::WillWithProperties will;
	will.topic = "t";
	will.message = std::span<const uint8>(willPayload);
	will.properties.willDelayInterval = 10U;
	will.properties.userPropertyPairs = std::span<const Mqtt::Version5::StringPair>(willUserProperties);

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	options.properties.sessionExpiryIntervalSeconds = 300U;
	options.properties.requestProblemInformation = false;
	options.properties.requestResponseInformation = true;
	options.properties.userProperties = std::span<const Plain5Client::UserProperty>(userProperties);
	options.will = will;

	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::vector<uint8> expected = Bytes({ 0x10U, 0x36U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x06U, 0x00U, 0x3CU, 0x15U,
		0x11U, 0x00U, 0x00U, 0x01U, 0x2CU,
		0x27U, 0x00U, 0x00U, 0x01U, 0x00U,
		0x19U, 0x01U,
		0x17U, 0x00U,
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v',
		0x00U, 0x01U, 'c',
		0x0CU, 0x18U, 0x00U, 0x00U, 0x00U, 0x0AU,
		0x26U, 0x00U, 0x01U, 'w', 0x00U, 0x01U, 'x',
		0x00U, 0x01U, 't',
		0x00U, 0x01U, 'w' });
	VHAL_CHECK(transport.written == expected);
	VHAL_CHECK(client.IsConnected());
}


// The CONNECT of the defaults: Clean Start 1, the Maximum Packet Size of the buffer, and no other property (the defaults are the spec's).
static void TestConnectWithDefaultsEncodesOnlyTheMaximumPacketSize() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Connack5Ok());

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(transport.written == Connect5Default());
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK(client.GetLastReasonCode() == Mqtt::Version5::ReasonCode::Success);
}


// The CONNACK properties that the client honors (MQTT 5.0 section 3.2.2.3): the limits of the server, and the Server Keep Alive. The Assigned Client
// Identifier is 2 bytes, and the buffer of the default builder is 64 bytes.
static void TestConnackPropertiesAreHonored() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Bytes({ 0x20U, 0x20U, 0x00U, 0x00U, 0x1DU,
		0x21U, 0x00U, 0x0AU,
		0x24U, 0x00U,
		0x25U, 0x00U,
		0x27U, 0x00U, 0x00U, 0x00U, 0x80U,
		0x22U, 0x00U, 0x05U,
		0x28U, 0x00U,
		0x29U, 0x01U,
		0x2AU, 0x00U,
		0x13U, 0x00U, 0x1EU,
		0x12U, 0x00U, 0x02U, 'a', 'b' }));

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);

	const Plain5Client::ServerLimits& limits = client.GetServerLimits();
	VHAL_CHECK(limits.receiveMaximum == 10U);
	VHAL_CHECK(limits.maximumQualityOfService == Mqtt::QualityOfService::AtMostOnce);
	VHAL_CHECK(!limits.retainAvailable);
	VHAL_CHECK(limits.maximumPacketSize.has_value());
	VHAL_CHECK(limits.maximumPacketSize.value() == 128U);
	VHAL_CHECK(limits.topicAliasMaximum == 5U);
	VHAL_CHECK(!limits.wildcardSubscriptionAvailable);
	VHAL_CHECK(limits.subscriptionIdentifiersAvailable);
	VHAL_CHECK(!limits.sharedSubscriptionAvailable);
	VHAL_CHECK(limits.serverKeepAliveSeconds.has_value());
	VHAL_CHECK(limits.serverKeepAliveSeconds.value() == 30U);
}


// The server's limits have the spec's defaults when a CONNACK gives none of them (MQTT 5.0 section 3.2.2.3).
static void TestConnackWithoutPropertiesKeepsTheSpecDefaults() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Connack5Ok());

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);

	const Plain5Client::ServerLimits& limits = client.GetServerLimits();
	VHAL_CHECK(limits.receiveMaximum == 65535U);
	VHAL_CHECK(limits.maximumQualityOfService == Mqtt::QualityOfService::ExactlyOnce);
	VHAL_CHECK(limits.retainAvailable);
	VHAL_CHECK(!limits.maximumPacketSize.has_value());
	VHAL_CHECK(limits.topicAliasMaximum == 0U);
	VHAL_CHECK(limits.wildcardSubscriptionAvailable);
	VHAL_CHECK(limits.subscriptionIdentifiersAvailable);
	VHAL_CHECK(limits.sharedSubscriptionAvailable);
	VHAL_CHECK(!limits.serverKeepAliveSeconds.has_value());
}


// A CONNACK with Reason Code 0x86 (Bad User Name or Password) refuses the connection: the status is authenticationFailed, the Reason Code is kept,
// and the transport closes with nothing sent after the CONNECT (MQTT 5.0 section 3.2.2.2).
static void TestConnackRefusalIsReportedAndClosed() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Bytes({ 0x20U, 0x03U, 0x00U, 0x86U, 0x00U }));

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::authenticationFailed);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(client.GetLastReasonCode() == Mqtt::Version5::ReasonCode::BadUserNameOrPassword);
	VHAL_CHECK(transport.written == Connect5Default());
}


// A server that assigns a Client Identifier: the reconnect uses the assigned one, so the second CONNECT carries "srv-1" (MQTT 5.0 section 3.2.2.3.7).
static void TestAssignedClientIdentifierIsUsedByTheReconnect() {
	ResetTest();
	FakeTransport transport;
	transport.advancesSystemClock = true;
	ReconnectClient client(transport);
	transport.Queue(Bytes({ 0x20U, 0x0BU, 0x00U, 0x00U, 0x08U, 0x12U, 0x00U, 0x05U, 's', 'r', 'v', '-', '1' }));

	ReconnectClient::ConnectOptions options;
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);

	transport.CloseFromPeer();
	VHAL_CHECK(client.Poll(0U) == ResultStatus::noConnection);
	transport.peerClosed = false;
	transport.Queue(Connack5Ok());

	std::size_t position = transport.written.size();
	VHAL_CHECK(client.Poll(1000U) == ResultStatus::ok);
	VHAL_CHECK(SimulatedNowMs() == 1000U);
	VHAL_CHECK(WrittenSince(transport, position) == Bytes({ 0x10U, 0x17U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x3CU, 0x05U,
		0x27U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U, 0x05U, 's', 'r', 'v', '-', '1' }));
}


// An assigned identifier longer than the buffer fails the Connect: a DISCONNECT with 0x80 is sent, and the call returns bufferOverflow.
static void TestAssignedClientIdentifierTooLongFailsTheConnect() {
	ResetTest();
	FakeTransport transport;
	ShortIdentifierClient client(transport);
	transport.Queue(Bytes({ 0x20U, 0x0BU, 0x00U, 0x00U, 0x08U, 0x12U, 0x00U, 0x05U, 's', 'r', 'v', '-', '1' }));

	ShortIdentifierClient::ConnectOptions options;
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::bufferOverflow);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(transport.written == Join({ Bytes({ 0x10U, 0x12U, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x3CU, 0x05U, 0x27U, 0x00U,
		0x00U, 0x01U, 0x00U, 0x00U, 0x00U }), DisconnectWithReason(0x80U) }));
}


// A server DISCONNECT closes the connection with the reason kept, and the client sends nothing back (MQTT 5.0 section 3.14.4).
static void TestServerDisconnectKeepsTheReasonAndSendsNothing() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Connack5Ok());

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);

	transport.Queue(DisconnectWithReason(0x8BU));
	client.Poll(0U);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(client.GetLastReasonCode() == Mqtt::Version5::ReasonCode::ServerShuttingDown);
	VHAL_CHECK(transport.written == Connect5Default());
}


// The client's DISCONNECT: Disconnect() sends the short form, and Disconnect(reason) sends the reason, for a code the client may send. A code that
// the client may not send is refused with invalidParameter, and the connection stays open (MQTT 5.0 section 3.14.2.1, Table 3-10).
static void TestClientDisconnectSendsTheShortFormOrTheReason() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Connack5Ok());

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	VHAL_CHECK(client.Disconnect(Mqtt::Version5::ReasonCode::ServerShuttingDown) == ResultStatus::invalidParameter);
	VHAL_CHECK(client.IsConnected());
	VHAL_CHECK(WrittenSince(transport, connected).empty());

	VHAL_CHECK(client.Disconnect(Mqtt::Version5::ReasonCode::DisconnectWithWillMessage) == ResultStatus::ok);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x04U));

	transport.Queue(Connack5Ok());
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t reconnected = transport.written.size();
	VHAL_CHECK(client.Disconnect() == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, reconnected) == DisconnectShort());
	VHAL_CHECK(!client.IsConnected());
}


// The inbound QoS 2 table holds one identifier, the Receive Maximum: a second PUBLISH at QoS 2 before the first one completes gets a DISCONNECT with
// 0x93 Receive Maximum exceeded, and the connection closes (MQTT 5.0 section 3.3.4, MQTT-3.3.4-8 and MQTT-3.3.4-9).
static void TestReceiveMaximumExceededDisconnects() {
	ResetTest();
	FakeTransport transport;
	OneSlotClient client(transport);
	transport.Queue(Connack5Ok());

	OneSlotClient::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(PublishQualityTwo(1U));
	transport.Queue(PublishQualityTwo(2U));
	client.Poll(0U);
	client.Poll(0U);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(WrittenSince(transport, connected) == Join({ Bytes({ 0x50U, 0x02U, 0x00U, 0x01U }), DisconnectWithReason(0x93U) }));
}


// A packet of the server larger than the receive buffer: the client sends a DISCONNECT with 0x95 Packet too large and closes (MQTT 5.0 section
// 3.1.2.11.4 and section 4.13). The client's own limit on what it sends is MQTT-3.2.2-15; MQTT-3.1.2-24 is the server's side of the same limit.
static void TestPacketLargerThanTheBufferIsRefusedWith0x95() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Connack5Ok());

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0x30U, 0xACU, 0x02U }));
	client.Poll(0U);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x95U));
}


// A malformed packet of the server: a PINGRESP with a body is a Malformed Packet, so the client sends a DISCONNECT with 0x81 and closes (MQTT 5.0
// section 4.13.1, MQTT-4.13.1-1 and MQTT-4.13.2-1).
static void TestMalformedPacketFromTheServerIsAnsweredWith0x81AndClosed() {
	ResetTest();
	FakeTransport transport;
	Plain5Client client(transport);
	transport.Queue(Connack5Ok());

	Plain5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(Bytes({ 0xD0U, 0x01U, 0x00U }));
	client.Poll(0U);
	VHAL_CHECK(!client.IsConnected());
	VHAL_CHECK(!transport.IsOpen());
	VHAL_CHECK(WrittenSince(transport, connected) == DisconnectWithReason(0x81U));
}


// A PUBACK with a Reason Code of 0x80 or above ends the QoS 1 entry, and the delivery handler gets nack: the message was refused (MQTT 5.0 section
// 3.4.2.1 and section 4.3.2).
static void TestPubackWithFailureCodeNacksTheDelivery() {
	ResetTest();
	FakeTransport transport;
	Qos5Client client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	transport.Queue(Connack5Ok());

	Qos5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	Qos5Client::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	std::vector<uint8> payload = Bytes({ 'x' });
	Result<uint16> published = client.Publish("a", SpanOf(payload), publishOptions);
	VHAL_CHECK(published.IsOk());
	VHAL_CHECK(published.Value() == 1U);
	VHAL_CHECK(WrittenSince(transport, connected) == PublishQualityOne(1U));

	transport.Queue(PubackWithReason(1U, 0x80U));
	client.Poll(0U);
	VHAL_CHECK(deliveries.size() == 1U);
	VHAL_CHECK(deliveries[0].identifier == 1U);
	VHAL_CHECK(deliveries[0].status == ResultStatus::nack);
	VHAL_CHECK(client.GetLastReasonCode() == Mqtt::Version5::ReasonCode::UnspecifiedError);
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 0U);
}


// A PUBREC with a Reason Code of 0x80 or above ends the QoS 2 exchange: no PUBREL is sent, the entry is freed and the delivery handler gets nack
// (MQTT 5.0 section 3.5.2.1 and section 4.3.3).
static void TestPubrecWithFailureCodeEndsTheExchangeWithoutPubrel() {
	ResetTest();
	FakeTransport transport;
	Qos5Client client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	transport.Queue(Connack5Ok());

	Qos5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	Qos5Client::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::ExactlyOnce;
	std::vector<uint8> payload = Bytes({ 'x' });
	Result<uint16> published = client.Publish("a", SpanOf(payload), publishOptions);
	VHAL_CHECK(published.IsOk());
	VHAL_CHECK(published.Value() == 1U);
	std::size_t afterPublish = transport.written.size();
	VHAL_CHECK(WrittenSince(transport, connected) == PublishQualityTwo(1U));

	transport.Queue(PubrecWithReason(1U, 0x80U));
	client.Poll(0U);
	VHAL_CHECK(WrittenSince(transport, afterPublish).empty());
	VHAL_CHECK(deliveries.size() == 1U);
	VHAL_CHECK(deliveries[0].identifier == 1U);
	VHAL_CHECK(deliveries[0].status == ResultStatus::nack);
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 0U);
}


// The SUBACK codes (MQTT 5.0 section 3.9.3): a code below 0x80 is granted, and a code of 0x80 or above is a refusal, reported as nack with the code
// kept in GetLastReasonCode.
static void TestSubackCodesAreGrantedOrRefused() {
	ResetTest();
	FakeTransport transport;
	Qos5Client client(transport);
	transport.Queue(Connack5Ok());

	Qos5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();

	transport.Queue(SubackWithReason(1U, 0x00U));
	VHAL_CHECK(client.Subscribe("a", &IgnoreMessage) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == SubscribeAtMostOnce(1U, 'a'));

	std::size_t subscribed = transport.written.size();
	transport.Queue(SubackWithReason(2U, 0x87U));
	VHAL_CHECK(client.Subscribe("b", &IgnoreMessage) == ResultStatus::nack);
	VHAL_CHECK(WrittenSince(transport, subscribed) == SubscribeAtMostOnce(2U, 'b'));
	VHAL_CHECK(client.GetLastReasonCode() == Mqtt::Version5::ReasonCode::NotAuthorized);
}


// Session Expiry Interval 0: the session ends with the connection, so the kept QoS 1 entry is discarded on the close (MQTT 3.1.2.11.2, MQTT-3.1.2-23,
// and section 4.1, MQTT-4.1.0-1 and MQTT-4.1.0-2). The CONNECT has Clean Start 0 and no Session Expiry Interval property.
static void TestSessionExpiryZeroDiscardsTheSessionOnClose() {
	ResetTest();
	FakeTransport transport;
	StoreClient client(transport);
	transport.Queue(Connack5Ok());

	StoreClient::ConnectOptions options;
	options.clientIdentifier = "c";
	options.cleanSession = false;
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	// The store client builds QoS 1, so the Receive Maximum (the in-flight count, 4) is sent with the Maximum Packet Size.
	VHAL_CHECK(transport.written == ConnectWithFlagsAndProperties(0x00U, { 0x21U, 0x00U, 0x04U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U }, 0x16U,
		{ 0x00U, 0x01U, 'c' }));

	std::vector<uint8> payload = Bytes({ 'x' });
	StoreClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	VHAL_CHECK(client.Publish("a", SpanOf(payload), publishOptions).IsOk());
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 1U);

	VHAL_CHECK(client.Disconnect() == ResultStatus::ok);
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 0U);
}


// Session Expiry Interval above 0: the session is kept across the close, and a Connect with Session Present 1 resends the kept QoS 1 PUBLISH with
// DUP (MQTT 3.1.2.11.2, MQTT-3.1.2-23, and section 4.4).
static void TestSessionExpiryAboveZeroKeepsTheSessionAndResendsWithDup() {
	ResetTest();
	FakeTransport transport;
	StoreClient client(transport);
	transport.Queue(Connack5Ok());

	StoreClient::ConnectOptions options;
	options.clientIdentifier = "c";
	options.cleanSession = false;
	options.properties.sessionExpiryIntervalSeconds = 300U;
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(transport.written == ConnectWithFlagsAndProperties(0x00U, { 0x11U, 0x00U, 0x00U, 0x01U, 0x2CU, 0x21U, 0x00U, 0x04U, 0x27U, 0x00U,
		0x00U, 0x01U, 0x00U }, 0x1BU, { 0x00U, 0x01U, 'c' }));

	std::vector<uint8> payload = Bytes({ 'x' });
	StoreClient::PublishOptions publishOptions;
	publishOptions.quality = Mqtt::QualityOfService::AtLeastOnce;
	VHAL_CHECK(client.Publish("a", SpanOf(payload), publishOptions).IsOk());
	VHAL_CHECK(client.Disconnect() == ResultStatus::ok);
	VHAL_CHECK(client.GetSessionStore().GetOutboundCount() == 1U);

	transport.Queue(Connack5SessionPresent());
	std::size_t reconnected = transport.written.size();
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, reconnected) == Join({ ConnectWithFlagsAndProperties(0x00U, { 0x11U, 0x00U, 0x00U, 0x01U, 0x2CU, 0x21U, 0x00U,
		0x04U, 0x27U, 0x00U, 0x00U, 0x01U, 0x00U }, 0x1BU, { 0x00U, 0x01U, 'c' }), Bytes({ 0x3AU, 0x07U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, 0x00U, 'x' }) }));
}


// The basic flows under MQTT 5.0: QoS 0 with no identifier, QoS 1 with its PUBACK, and QoS 2 with its PUBREC, PUBREL and PUBCOMP (MQTT 5.0 sections 4.3.1
// to 4.3.3). The PUBREL and the PUBCOMP of a Success are the short form.
static void TestBasicQualityFlowsUnderVersion5() {
	ResetTest();
	FakeTransport transport;
	Qos5Client client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	transport.Queue(Connack5Ok());

	Qos5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	VHAL_CHECK(client.Publish("a", SpanOf(payload)) == ResultStatus::ok);
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x30U, 0x05U, 0x00U, 0x01U, 'a', 0x00U, 'x' }));
	std::size_t afterQualityZero = transport.written.size();

	Qos5Client::PublishOptions qualityOne;
	qualityOne.quality = Mqtt::QualityOfService::AtLeastOnce;
	VHAL_CHECK(client.Publish("a", SpanOf(payload), qualityOne).IsOk());
	VHAL_CHECK(WrittenSince(transport, afterQualityZero) == PublishQualityOne(1U));
	transport.Queue(Bytes({ 0x40U, 0x02U, 0x00U, 0x01U }));
	client.Poll(0U);
	VHAL_CHECK(deliveries.size() == 1U);
	VHAL_CHECK(deliveries[0].identifier == 1U);
	VHAL_CHECK(deliveries[0].status == ResultStatus::ok);

	std::size_t afterQualityOne = transport.written.size();
	Qos5Client::PublishOptions qualityTwo;
	qualityTwo.quality = Mqtt::QualityOfService::ExactlyOnce;
	VHAL_CHECK(client.Publish("a", SpanOf(payload), qualityTwo).IsOk());
	VHAL_CHECK(WrittenSince(transport, afterQualityOne) == PublishQualityTwo(2U));
	std::size_t afterPublishTwo = transport.written.size();
	transport.Queue(Bytes({ 0x50U, 0x02U, 0x00U, 0x02U }));
	client.Poll(0U);
	VHAL_CHECK(WrittenSince(transport, afterPublishTwo) == Bytes({ 0x62U, 0x02U, 0x00U, 0x02U }));
	transport.Queue(Bytes({ 0x70U, 0x02U, 0x00U, 0x02U }));
	client.Poll(0U);
	VHAL_CHECK(deliveries.size() == 2U);
	VHAL_CHECK(deliveries[1].identifier == 2U);
	VHAL_CHECK(deliveries[1].status == ResultStatus::ok);
}


// The limits that the client enforces on what it sends (MQTT 5.0 sections 3.2.2.3.4, 3.2.2.3.5, 3.2.2.3.6, 3.2.2.3.11): a QoS above the server's Maximum
// QoS is notSupported, RETAIN when the server has no retain is notSupported, a packet larger than the server's Maximum Packet Size is bufferOverflow
// and not sent, and a SUBSCRIBE with a wildcard the server does not support is notSupported with nothing sent.
static void TestServerLimitsRefuseWhatTheServerCannotTake() {
	ResetTest();
	FakeTransport transport;
	Qos5Client client(transport);
	transport.Queue(Bytes({ 0x20U, 0x0EU, 0x00U, 0x00U, 0x0BU, 0x24U, 0x00U, 0x25U, 0x00U, 0x27U, 0x00U, 0x00U, 0x00U, 0x10U, 0x28U, 0x00U }));

	Qos5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });
	std::vector<uint8> bigPayload(20U, 'y');

	Qos5Client::PublishOptions qualityOne;
	qualityOne.quality = Mqtt::QualityOfService::AtLeastOnce;
	Result<uint16> refusedQuality = client.Publish("a", SpanOf(payload), qualityOne);
	VHAL_CHECK(refusedQuality.IsErr());
	VHAL_CHECK(refusedQuality.Error() == ResultStatus::notSupported);

	VHAL_CHECK(client.Publish("a", SpanOf(payload), true) == ResultStatus::notSupported);
	VHAL_CHECK(client.Publish("a", SpanOf(bigPayload)) == ResultStatus::bufferOverflow);
	VHAL_CHECK(WrittenSince(transport, connected).empty());

	VHAL_CHECK(client.Publish("a", SpanOf(payload)) == ResultStatus::ok);
	std::size_t afterPublish = transport.written.size();
	VHAL_CHECK(WrittenSince(transport, connected) == Bytes({ 0x30U, 0x05U, 0x00U, 0x01U, 'a', 0x00U, 'x' }));
	VHAL_CHECK(client.Subscribe("a/#", &IgnoreMessage) == ResultStatus::notSupported);
	VHAL_CHECK(WrittenSince(transport, afterPublish).empty());
}


// The Receive Maximum of the server is the in-flight limit: with a limit of 1, a second QoS 1 PUBLISH before the PUBACK of the first gets filled, and
// nothing is sent for it. Once the PUBACK arrives, the next PUBLISH goes out (MQTT 5.0 section 3.2.2.3.3 and section 4.9).
static void TestServerReceiveMaximumLimitsTheOutboundInFlight() {
	ResetTest();
	FakeTransport transport;
	Qos5Client client(transport);
	client.SetDeliveryHandler(&RecordDelivery);
	transport.Queue(Bytes({ 0x20U, 0x06U, 0x00U, 0x00U, 0x03U, 0x21U, 0x00U, 0x01U }));

	Qos5Client::ConnectOptions options;
	options.clientIdentifier = "c";
	VHAL_CHECK(client.Connect("h", 1883U, options) == ResultStatus::ok);
	std::size_t connected = transport.written.size();
	std::vector<uint8> payload = Bytes({ 'x' });

	Qos5Client::PublishOptions qualityOne;
	qualityOne.quality = Mqtt::QualityOfService::AtLeastOnce;
	VHAL_CHECK(client.Publish("a", SpanOf(payload), qualityOne).IsOk());
	std::size_t afterFirst = transport.written.size();
	Result<uint16> second = client.Publish("a", SpanOf(payload), qualityOne);
	VHAL_CHECK(second.IsErr());
	VHAL_CHECK(second.Error() == ResultStatus::filled);
	VHAL_CHECK(WrittenSince(transport, connected) == PublishQualityOne(1U));

	transport.Queue(Bytes({ 0x40U, 0x02U, 0x00U, 0x01U }));
	client.Poll(0U);
	Result<uint16> third = client.Publish("a", SpanOf(payload), qualityOne);
	VHAL_CHECK(third.IsOk());
	VHAL_CHECK(third.Value() == 2U);
	VHAL_CHECK(WrittenSince(transport, afterFirst) == PublishQualityOne(2U));
}


int main() {
	TestConnectEncodesEveryPropertyAndTheWill();
	TestConnectWithDefaultsEncodesOnlyTheMaximumPacketSize();
	TestConnackPropertiesAreHonored();
	TestConnackWithoutPropertiesKeepsTheSpecDefaults();
	TestConnackRefusalIsReportedAndClosed();
	TestAssignedClientIdentifierIsUsedByTheReconnect();
	TestAssignedClientIdentifierTooLongFailsTheConnect();
	TestServerDisconnectKeepsTheReasonAndSendsNothing();
	TestClientDisconnectSendsTheShortFormOrTheReason();
	TestReceiveMaximumExceededDisconnects();
	TestPacketLargerThanTheBufferIsRefusedWith0x95();
	TestMalformedPacketFromTheServerIsAnsweredWith0x81AndClosed();
	TestPubackWithFailureCodeNacksTheDelivery();
	TestPubrecWithFailureCodeEndsTheExchangeWithoutPubrel();
	TestSubackCodesAreGrantedOrRefused();
	TestSessionExpiryZeroDiscardsTheSessionOnClose();
	TestSessionExpiryAboveZeroKeepsTheSessionAndResendsWithDup();
	TestBasicQualityFlowsUnderVersion5();
	TestServerLimitsRefuseWhatTheServerCannotTake();
	TestServerReceiveMaximumLimitsTheOutboundInFlight();
	return VhalCheck::Finish("TestClientVersion5Connect");
}
