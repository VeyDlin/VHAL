// The MQTT 5.0 connection packets (Version5/ConnectPackets.h): CONNECT, CONNACK, DISCONNECT and AUTH with every field set, byte for byte and
// back again, the short forms of DISCONNECT and AUTH, each value rule of the spec with the status it returns, the body cut at every length,
// the refusals of Encode (which write nothing), the Reason Code table of MQTT 5.0 section 2.4 for each packet, and PINGREQ and PINGRESP. The
// expected bytes are written out by hand from the layouts of MQTT 5.0 sections 3.1, 3.2, 3.14 and 3.15, with each Property Length summed by
// hand, and are not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Version5/ConnectPackets.h>
#include <Protocols/Network/Mqtt/Version5/Properties.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <vector>


using Mqtt::FixedHeader;
using Mqtt::PacketType;
using Mqtt::QualityOfService;
using Mqtt::Writer;
using Mqtt::Version5::AuthenticationPacket;
using Mqtt::Version5::ConnectAcknowledgePacket;
using Mqtt::Version5::ConnectPacket;
using Mqtt::Version5::DisconnectPacket;
using Mqtt::Version5::IsReasonCodeAllowed;
using Mqtt::Version5::PingRequestPacket;
using Mqtt::Version5::PingResponsePacket;
using Mqtt::Version5::PropertyIdentifier;
using Mqtt::Version5::ReasonCode;
using Mqtt::Version5::UserPropertyView;
using Mqtt::Version5::WillMessage;


static constexpr uint8 Sentinel = 0xEEU;

// The values that the full packets use. They have static storage, so the views in the packets stay valid.
static constexpr std::array<uint8, 2> AuthenticationDataBytes = { 0xAAU, 0xBBU };
static constexpr std::array<uint8, 2> CorrelationBytes = { 0x0DU, 0x0AU };
static constexpr std::array<uint8, 2> WillMessageBytes = { 'h', 'i' };
static constexpr std::array<uint8, 3> ConnectPasswordBytes = { 0xA1U, 0xA2U, 0xA3U };
static constexpr std::array<uint8, 7> KeyValueBytes = { 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' };
static constexpr std::array<uint8, 7> WillKeyValueBytes = { 0x26U, 0x00U, 0x01U, 'w', 0x00U, 0x01U, 'x' };


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// The body of a CONNECT with the given connect flags, a Keep Alive of 60, a one-byte Property Length, the properties, and the payload.
static std::vector<uint8> ConnectBodyWith(uint8 connectFlags, const std::vector<uint8>& properties, const std::vector<uint8>& payload) {
	std::vector<uint8> body = { 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, connectFlags, 0x00U, 0x3CU };
	body.push_back(static_cast<uint8>(properties.size()));
	body.insert(body.end(), properties.begin(), properties.end());
	body.insert(body.end(), payload.begin(), payload.end());
	return body;
}


// The payload of a CONNECT with only the client identifier "c".
static std::vector<uint8> ClientPayload() {
	return { 0x00U, 0x01U, 'c' };
}


// The full CONNECT packet with every field set (MQTT 5.0 sections 3.1.2.11 and 3.1.3). The Remaining Length is 107, and the Property Length of
// the CONNECT properties is 40, and that of the Will Properties is 34.
static std::vector<uint8> FullConnectBytes() {
	return {
		// Fixed header: CONNECT, flags 0, Remaining Length 107 (MQTT 5.0 section 2.1.4)
		0x10U, 0x6BU,
		// Protocol name "MQTT" and protocol level 5 (sections 3.1.2.1 and 3.1.2.2)
		0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U,
		// Connect flags: Clean Start, Will Flag, Will QoS 1, Will Retain, Password Flag, User Name Flag (section 3.1.2.3)
		0xEEU,
		// Keep Alive 60 (section 3.1.2.10)
		0x00U, 0x3CU,
		// Property Length 40 (section 3.1.2.11.1)
		0x28U,
		0x11U, 0x00U, 0x00U, 0x0EU, 0x10U,            // Session Expiry Interval 3600
		0x21U, 0x00U, 0x0AU,                           // Receive Maximum 10
		0x27U, 0x00U, 0x01U, 0x00U, 0x00U,            // Maximum Packet Size 65536
		0x22U, 0x00U, 0x05U,                           // Topic Alias Maximum 5
		0x19U, 0x01U,                                  // Request Response Information 1
		0x17U, 0x00U,                                  // Request Problem Information 0
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v',  // User Property "k" = "v"
		0x15U, 0x00U, 0x05U, 'p', 'l', 'a', 'i', 'n', // Authentication Method "plain"
		0x16U, 0x00U, 0x02U, 0xAAU, 0xBBU,            // Authentication Data
		// Client Identifier "c1" (section 3.1.3.1)
		0x00U, 0x02U, 'c', '1',
		// Will Property Length 34 (section 3.1.3.2.1)
		0x22U,
		0x18U, 0x00U, 0x00U, 0x00U, 0x0AU,            // Will Delay Interval 10
		0x01U, 0x01U,                                  // Payload Format Indicator 1
		0x02U, 0x00U, 0x00U, 0x01U, 0x2CU,            // Message Expiry Interval 300
		0x03U, 0x00U, 0x01U, 't',                      // Content Type "t"
		0x08U, 0x00U, 0x03U, 'r', '/', 't',            // Response Topic "r/t"
		0x09U, 0x00U, 0x02U, 0x0DU, 0x0AU,            // Correlation Data
		0x26U, 0x00U, 0x01U, 'w', 0x00U, 0x01U, 'x',  // User Property "w" = "x"
		// Will Topic "w/t" and Will Payload "hi" (sections 3.1.3.3 and 3.1.3.4)
		0x00U, 0x03U, 'w', '/', 't',
		0x00U, 0x02U, 'h', 'i',
		// User Name "u" (section 3.1.3.5)
		0x00U, 0x01U, 'u',
		// Password of three bytes (section 3.1.3.6)
		0x00U, 0x03U, 0xA1U, 0xA2U, 0xA3U
	};
}


// The full CONNECT packet as the struct, with the views into the static storage above.
static ConnectPacket FullConnect() {
	ConnectPacket packet;
	packet.cleanStart = true;
	packet.keepAliveSeconds = 60U;
	packet.clientIdentifier = "c1";

	WillMessage will;
	will.topic = "w/t";
	will.message = WillMessageBytes;
	will.quality = QualityOfService::AtLeastOnce;
	will.retain = true;
	will.willDelayInterval = 10U;
	will.payloadFormatIndicator = true;
	will.messageExpiryInterval = 300U;
	will.contentType = "t";
	will.responseTopic = "r/t";
	will.correlationData = std::span<const uint8>(CorrelationBytes);
	will.userProperties = UserPropertyView(std::span<const uint8>(WillKeyValueBytes));
	packet.will = will;

	packet.userName = "u";
	packet.password = std::span<const uint8>(ConnectPasswordBytes);
	packet.sessionExpiryInterval = 3600U;
	packet.receiveMaximum = 10U;
	packet.maximumPacketSize = 65536U;
	packet.topicAliasMaximum = 5U;
	packet.requestResponseInformation = true;
	packet.requestProblemInformation = false;
	packet.userProperties = UserPropertyView(std::span<const uint8>(KeyValueBytes));
	packet.authenticationMethod = "plain";
	packet.authenticationData = std::span<const uint8>(AuthenticationDataBytes);
	return packet;
}


// The full CONNACK packet with every field set: Session Present, and a Property Length of 64 (MQTT 5.0 section 3.2.2.3).
static std::vector<uint8> FullConnectAcknowledgeBytes() {
	return {
		// Fixed header: CONNACK, Remaining Length 67
		0x20U, 0x43U,
		// Connect Acknowledge Flags with Session Present, and the reason code Success (sections 3.2.2.1 and 3.2.2.2)
		0x01U, 0x00U,
		// Property Length 64 (section 3.2.2.3.1)
		0x40U,
		0x11U, 0x00U, 0x00U, 0x00U, 0x3CU,           // Session Expiry Interval 60
		0x21U, 0x00U, 0x14U,                          // Receive Maximum 20
		0x24U, 0x01U,                                 // Maximum QoS 1
		0x25U, 0x00U,                                 // Retain Available 0
		0x27U, 0x00U, 0x00U, 0x10U, 0x00U,           // Maximum Packet Size 4096
		0x12U, 0x00U, 0x01U, 'a',                     // Assigned Client Identifier "a"
		0x22U, 0x00U, 0x0AU,                          // Topic Alias Maximum 10
		0x1FU, 0x00U, 0x02U, 'o', 'k',                // Reason String "ok"
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v', // User Property "k" = "v"
		0x28U, 0x01U,                                 // Wildcard Subscription Available 1
		0x29U, 0x00U,                                 // Subscription Identifiers Available 0
		0x2AU, 0x01U,                                 // Shared Subscription Available 1
		0x13U, 0x00U, 0x1EU,                          // Server Keep Alive 30
		0x1AU, 0x00U, 0x02U, 'r', 'i',                // Response Information "ri"
		0x1CU, 0x00U, 0x03U, 's', 'r', 'v',          // Server Reference "srv"
		0x15U, 0x00U, 0x01U, 'm',                     // Authentication Method "m"
		0x16U, 0x00U, 0x01U, 0x01U                    // Authentication Data 0x01
	};
}


// The full DISCONNECT packet: the reason 0x8E and four properties, a Property Length of 22 (MQTT 5.0 section 3.14.2).
static std::vector<uint8> FullDisconnectBytes() {
	return {
		0xE0U, 0x18U,
		0x8EU,
		0x16U,
		0x11U, 0x00U, 0x00U, 0x01U, 0x2CU,          // Session Expiry Interval 300
		0x1CU, 0x00U, 0x01U, 's',                    // Server Reference "s"
		0x1FU, 0x00U, 0x03U, 'b', 'y', 'e',          // Reason String "bye"
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' // User Property "k" = "v"
	};
}


// The full AUTH packet: Continue authentication and four properties, a Property Length of 25 (MQTT 5.0 section 3.15.2).
static std::vector<uint8> FullAuthenticationBytes() {
	return {
		0xF0U, 0x1BU,
		0x18U,
		0x19U,
		0x15U, 0x00U, 0x05U, 's', 'c', 'r', 'a', 'm',  // Authentication Method "scram"
		0x16U, 0x00U, 0x02U, 0x01U, 0x02U,             // Authentication Data
		0x1FU, 0x00U, 0x02U, 'g', 'o',                 // Reason String "go"
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v'   // User Property "k" = "v"
	};
}


// Encodes a CONNECT into a buffer of exactly the expected size, and checks the bytes.
static void ExpectConnectBytes(const ConnectPacket& packet, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// Decodes the body that follows the two-byte fixed header of the expected bytes, and checks the status.
static void ExpectConnectDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<ConnectPacket> result = ConnectPacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Decodes a CONNACK body with the given fixed header flags, and checks the status.
static void ExpectConnectAcknowledgeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<ConnectAcknowledgePacket> result = ConnectAcknowledgePacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Decodes a DISCONNECT body with the given fixed header flags, and checks the status.
static void ExpectDisconnectStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<DisconnectPacket> result = DisconnectPacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Decodes an AUTH body with the given fixed header flags, and checks the status.
static void ExpectAuthenticationStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<AuthenticationPacket> result = AuthenticationPacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// ---- CONNECT ----

static void EncodesTheFullConnectByteForByte() {
	ExpectConnectBytes(FullConnect(), FullConnectBytes());
}


static void EncodesTheMinimalConnectByteForByte() {
	ConnectPacket packet;
	packet.clientIdentifier = "c";
	ExpectConnectBytes(packet, { 0x10U, 0x0EU, 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x05U, 0x02U, 0x00U, 0x00U, 0x00U, 0x00U, 0x01U, 'c' });
}


static void DecodesTheFullConnectWithEveryField() {
	std::vector<uint8> bytes = FullConnectBytes();
	std::span<const uint8> body = std::span<const uint8>(bytes).subspan(2);
	Result<ConnectPacket> decoded = ConnectPacket::Decode(0U, body);
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsErr()) {
		return;
	}

	const ConnectPacket& packet = decoded.Value();
	VHAL_CHECK(packet.cleanStart);
	VHAL_CHECK_EQ(packet.keepAliveSeconds, 60U);
	VHAL_CHECK_EQ(packet.clientIdentifier, "c1");
	VHAL_CHECK(packet.will.has_value());
	if (packet.will.has_value()) {
		const WillMessage& will = packet.will.value();
		VHAL_CHECK_EQ(will.topic, "w/t");
		VHAL_CHECK_EQ(will.message.size(), 2U);
		VHAL_CHECK(will.quality == QualityOfService::AtLeastOnce);
		VHAL_CHECK(will.retain);
		VHAL_CHECK_EQ(will.willDelayInterval.value_or(0U), 10U);
		VHAL_CHECK(will.payloadFormatIndicator.value_or(false));
		VHAL_CHECK_EQ(will.messageExpiryInterval.value_or(0U), 300U);
		VHAL_CHECK_EQ(will.contentType.value_or(""), "t");
		VHAL_CHECK_EQ(will.responseTopic.value_or(""), "r/t");
		VHAL_CHECK(will.correlationData.has_value());
		VHAL_CHECK_EQ(will.userProperties.GetSize(), 7U);
	}

	VHAL_CHECK_EQ(packet.userName.value_or(""), "u");
	VHAL_CHECK(packet.password.has_value());
	VHAL_CHECK_EQ(packet.password.value_or(std::span<const uint8>{}).size(), 3U);
	VHAL_CHECK_EQ(packet.sessionExpiryInterval.value_or(0U), 3600U);
	VHAL_CHECK_EQ(packet.receiveMaximum.value_or(0U), 10U);
	VHAL_CHECK_EQ(packet.maximumPacketSize.value_or(0U), 65536U);
	VHAL_CHECK_EQ(packet.topicAliasMaximum.value_or(0U), 5U);
	VHAL_CHECK(packet.requestResponseInformation.value_or(false));
	VHAL_CHECK(packet.requestProblemInformation.has_value());
	VHAL_CHECK(packet.requestProblemInformation.value_or(true) == false);
	VHAL_CHECK_EQ(packet.userProperties.GetSize(), 7U);
	VHAL_CHECK_EQ(packet.authenticationMethod.value_or(""), "plain");
	VHAL_CHECK_EQ(packet.authenticationData.value_or(std::span<const uint8>{}).size(), 2U);

	// The packet round-trips: what it decodes to encodes to the same bytes.
	ExpectConnectBytes(packet, bytes);
}


static void DecodesTheMinimalConnectWithItsDefaults() {
	std::vector<uint8> body = ConnectBodyWith(0x00U, {}, ClientPayload());
	Result<ConnectPacket> decoded = ConnectPacket::Decode(0U, std::span<const uint8>(body));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK(decoded.Value().cleanStart == false);
		VHAL_CHECK_EQ(decoded.Value().clientIdentifier, "c");
		VHAL_CHECK(decoded.Value().will.has_value() == false);
		VHAL_CHECK(decoded.Value().sessionExpiryInterval.has_value() == false);
	}
}


static void AcceptsAPasswordWithoutAUserNameInMqtt5() {
	// MQTT 5.0 section 3.1.2.9 allows a Password with no User Name (MQTT 3.1.1 refused it).
	std::vector<uint8> payload = ClientPayload();
	payload.insert(payload.end(), { 0x00U, 0x01U, 'p' });
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x40U, {}, payload), ResultStatus::ok);
}


static void RefusesTheValueRulesOfConnect() {
	// The Receive Maximum of 0 (section 3.1.2.11.3).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, { 0x21U, 0x00U, 0x00U }, ClientPayload()), ResultStatus::protocolError);
	// The Maximum Packet Size of 0 (section 3.1.2.11.4).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, { 0x27U, 0x00U, 0x00U, 0x00U, 0x00U }, ClientPayload()), ResultStatus::protocolError);
	// A Request Response Information of 2 (section 3.1.2.11.6).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, { 0x19U, 0x02U }, ClientPayload()), ResultStatus::protocolError);
	// A Request Problem Information of 2 (section 3.1.2.11.7).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, { 0x17U, 0x02U }, ClientPayload()), ResultStatus::protocolError);
	// Authentication Data with no Authentication Method (section 3.1.2.11.10).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, { 0x16U, 0x00U, 0x01U, 0xAAU }, ClientPayload()), ResultStatus::protocolError);
	// A Session Expiry Interval twice (section 2.2.2.2).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, { 0x11U, 0x00U, 0x00U, 0x00U, 0x01U, 0x11U, 0x00U, 0x00U, 0x00U, 0x02U }, ClientPayload()),
		ResultStatus::protocolError);
}


static void RefusesTheWillRulesOfConnect() {
	// A Will QoS of 3 is a Malformed Packet (section 3.1.2.6, MQTT-3.1.2-12).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x1CU, {}, ClientPayload()), ResultStatus::invalidData);
	// Will QoS 1 with no Will Flag, and Will Retain with no Will Flag (MQTT-3.1.2-11, MQTT-3.1.2-13).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x08U, {}, ClientPayload()), ResultStatus::protocolError);
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x20U, {}, ClientPayload()), ResultStatus::protocolError);

	// A Payload Format Indicator of 2 in the Will Properties (section 3.1.3.2.3). The will is QoS 0, topic "t", payload empty.
	std::vector<uint8> badIndicator = ClientPayload();
	badIndicator.insert(badIndicator.end(), { 0x02U, 0x01U, 0x02U, 0x00U, 0x01U, 't', 0x00U, 0x00U });
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x04U, {}, badIndicator), ResultStatus::protocolError);

	// A Will Topic with a wildcard is not a Topic Name (section 4.7.1).
	std::vector<uint8> wildcardTopic = ClientPayload();
	wildcardTopic.insert(wildcardTopic.end(), { 0x00U, 0x00U, 0x03U, 'a', '/', '#', 0x00U, 0x00U });
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x04U, {}, wildcardTopic), ResultStatus::protocolError);

	// A Will Payload that is cut short (section 3.1.3.4).
	std::vector<uint8> shortPayload = ClientPayload();
	shortPayload.insert(shortPayload.end(), { 0x00U, 0x00U, 0x01U, 't', 0x00U, 0x05U, 'x' });
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x04U, {}, shortPayload), ResultStatus::invalidData);
}


static void RefusesTheStructureRulesOfConnect() {
	// The reserved bit of the connect flags (section 3.1.2.3, MQTT-3.1.2-3).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x03U, {}, ClientPayload()), ResultStatus::protocolError);
	// Fixed header flags that are not 0 (MQTT 2.1.3-1).
	ExpectConnectDecodeStatus(0x01U, ConnectBodyWith(0x02U, {}, ClientPayload()), ResultStatus::protocolError);
	// A protocol name other than "MQTT" (section 3.1.2.1).
	ExpectConnectDecodeStatus(0U, { 0x00U, 0x06U, 'M', 'Q', 'I', 's', 'd', 'p', 0x05U, 0x02U, 0x00U, 0x3CU, 0x00U, 0x00U, 0x00U, 0x01U, 'c' },
		ResultStatus::protocolError);
	// A protocol level other than 5 is not supported, so the server answers with 0x84 (section 3.1.2.2).
	ExpectConnectDecodeStatus(0U, { 0x00U, 0x04U, 'M', 'Q', 'T', 'T', 0x04U, 0x02U, 0x00U, 0x3CU, 0x00U, 0x00U, 0x00U, 0x01U, 'c' },
		ResultStatus::notSupported);
	// A client identifier that is not valid UTF-8, and one that holds U+0000 (MQTT 1.5.4).
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, {}, { 0x00U, 0x02U, 0xC0U, 0x80U }), ResultStatus::invalidData);
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, {}, { 0x00U, 0x01U, 0x00U }), ResultStatus::invalidData);
	// A byte after the payload (section 3.1.3).
	std::vector<uint8> trailing = ClientPayload();
	trailing.push_back(0xFFU);
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x02U, {}, trailing), ResultStatus::invalidData);
	// A Password Flag with no Password in the payload.
	ExpectConnectDecodeStatus(0U, ConnectBodyWith(0x40U, {}, ClientPayload()), ResultStatus::invalidData);
}


static void DecodeOfAConnectBodyCutAtEveryLengthRefuses() {
	std::vector<uint8> bytes = FullConnectBytes();
	std::span<const uint8> body = std::span<const uint8>(bytes).subspan(2);
	for (std::size_t length = 0; length < body.size(); length++) {
		Result<ConnectPacket> decoded = ConnectPacket::Decode(0U, body.first(length));
		VHAL_CHECK(decoded.IsErr());
	}
}


static void EncodeRefusesInvalidFieldsAndFullBuffersWithoutWriting() {
	ConnectPacket packet;
	packet.clientIdentifier = "c";
	packet.receiveMaximum = 0U;
	std::vector<uint8> buffer(32U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);

	ConnectPacket minimal;
	minimal.clientIdentifier = "c";
	std::vector<uint8> small(15U, Sentinel);
	Writer smallWriter{ std::span<uint8>(small) };
	VHAL_CHECK_EQ(minimal.Encode(smallWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(smallWriter.GetSize(), 0U);
	VHAL_CHECK_EQ(minimal.GetRemainingLength().ValueOr(0U), 14U);
}


// ---- CONNACK ----

static void EncodesAndDecodesTheFullConnectAcknowledge() {
	ConnectAcknowledgePacket packet;
	packet.sessionPresent = true;
	packet.reasonCode = ReasonCode::Success;
	packet.sessionExpiryInterval = 60U;
	packet.receiveMaximum = 20U;
	packet.maximumQualityOfService = QualityOfService::AtLeastOnce;
	packet.retainAvailable = false;
	packet.maximumPacketSize = 4096U;
	packet.assignedClientIdentifier = "a";
	packet.topicAliasMaximum = 10U;
	packet.reasonString = "ok";
	packet.userProperties = UserPropertyView(std::span<const uint8>(KeyValueBytes));
	packet.wildcardSubscriptionAvailable = true;
	packet.subscriptionIdentifiersAvailable = false;
	packet.sharedSubscriptionAvailable = true;
	packet.serverKeepAliveSeconds = 30U;
	packet.responseInformation = "ri";
	packet.serverReference = "srv";
	packet.authenticationMethod = "m";
	static constexpr std::array<uint8, 1> ackData = { 0x01U };
	packet.authenticationData = std::span<const uint8>(ackData);

	std::vector<uint8> expected = FullConnectAcknowledgeBytes();
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK(buffer == expected);

	Result<ConnectAcknowledgePacket> decoded = ConnectAcknowledgePacket::Decode(0U, std::span<const uint8>(expected).subspan(2));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		const ConnectAcknowledgePacket& back = decoded.Value();
		VHAL_CHECK(back.sessionPresent);
		VHAL_CHECK(back.reasonCode == ReasonCode::Success);
		VHAL_CHECK_EQ(back.sessionExpiryInterval.value_or(0U), 60U);
		VHAL_CHECK_EQ(back.receiveMaximum.value_or(0U), 20U);
		VHAL_CHECK(back.maximumQualityOfService.value_or(QualityOfService::AtMostOnce) == QualityOfService::AtLeastOnce);
		VHAL_CHECK(back.retainAvailable.value_or(true) == false);
		VHAL_CHECK_EQ(back.maximumPacketSize.value_or(0U), 4096U);
		VHAL_CHECK_EQ(back.assignedClientIdentifier.value_or(""), "a");
		VHAL_CHECK_EQ(back.topicAliasMaximum.value_or(0U), 10U);
		VHAL_CHECK_EQ(back.reasonString.value_or(""), "ok");
		VHAL_CHECK_EQ(back.userProperties.GetSize(), 7U);
		VHAL_CHECK(back.wildcardSubscriptionAvailable.value_or(false));
		VHAL_CHECK(back.subscriptionIdentifiersAvailable.value_or(true) == false);
		VHAL_CHECK(back.sharedSubscriptionAvailable.value_or(false));
		VHAL_CHECK_EQ(back.serverKeepAliveSeconds.value_or(0U), 30U);
		VHAL_CHECK_EQ(back.responseInformation.value_or(""), "ri");
		VHAL_CHECK_EQ(back.serverReference.value_or(""), "srv");
		VHAL_CHECK_EQ(back.authenticationMethod.value_or(""), "m");
		VHAL_CHECK_EQ(back.authenticationData.value_or(std::span<const uint8>{}).size(), 1U);
	}
}


static void EncodesTheMinimalConnectAcknowledge() {
	ConnectAcknowledgePacket packet;
	std::vector<uint8> buffer(5U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK(buffer == std::vector<uint8>({ 0x20U, 0x03U, 0x00U, 0x00U, 0x00U }));
}


static void RefusesTheRulesOfConnectAcknowledge() {
	// Fixed header flags that are not 0 (MQTT 2.1.3-1).
	ExpectConnectAcknowledgeStatus(0x01U, { 0x00U, 0x00U, 0x00U }, ResultStatus::protocolError);
	// Reserved bits 7 to 1 of the acknowledge flags (section 3.2.2.1, MQTT-3.2.2-1).
	ExpectConnectAcknowledgeStatus(0U, { 0x02U, 0x00U, 0x00U }, ResultStatus::protocolError);
	// A reason code that CONNACK does not carry (section 3.2.2.2): 0x01 is a granted QoS.
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x01U, 0x00U }, ResultStatus::protocolError);
	// Session Present with a non-zero reason code (MQTT-3.2.2-6).
	ExpectConnectAcknowledgeStatus(0U, { 0x01U, 0x85U, 0x00U }, ResultStatus::protocolError);
	// A Receive Maximum of 0 (section 3.2.2.3.3).
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x03U, 0x21U, 0x00U, 0x00U }, ResultStatus::protocolError);
	// A Maximum QoS of 2 (section 3.2.2.3.4).
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x02U, 0x24U, 0x02U }, ResultStatus::protocolError);
	// A Maximum Packet Size of 0 (section 3.2.2.3.6).
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x05U, 0x27U, 0x00U, 0x00U, 0x00U, 0x00U }, ResultStatus::protocolError);
	// A Retain Available of 2 (section 3.2.2.3.5), and a Wildcard Subscription Available of 2 (section 3.2.2.3.11).
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x02U, 0x25U, 0x02U }, ResultStatus::protocolError);
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x02U, 0x28U, 0x02U }, ResultStatus::protocolError);
	// A Receive Maximum twice (section 2.2.2.2).
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x06U, 0x21U, 0x00U, 0x01U, 0x21U, 0x00U, 0x02U }, ResultStatus::protocolError);
	// A Will Delay Interval, which is not a CONNACK property (section 2.2.2.2): a Malformed Packet.
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x05U, 0x18U, 0x00U, 0x00U, 0x00U, 0x0AU }, ResultStatus::invalidData);
	// A body with no Property Length, and a byte after the properties.
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U }, ResultStatus::invalidData);
	ExpectConnectAcknowledgeStatus(0U, { 0x00U, 0x00U, 0x00U, 0xFFU }, ResultStatus::invalidData);
}


static void EncodeRefusesASessionPresentWithANonZeroCodeWithoutWriting() {
	ConnectAcknowledgePacket packet;
	packet.sessionPresent = true;
	packet.reasonCode = ReasonCode::ServerUnavailable;
	std::vector<uint8> buffer(8U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
}


// ---- DISCONNECT ----

static void EncodesAndDecodesTheFullDisconnect() {
	DisconnectPacket packet;
	packet.reasonCode = ReasonCode::SessionTakenOver;
	packet.sessionExpiryInterval = 300U;
	packet.serverReference = "s";
	packet.reasonString = "bye";
	packet.userProperties = UserPropertyView(std::span<const uint8>(KeyValueBytes));

	std::vector<uint8> expected = FullDisconnectBytes();
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK(buffer == expected);

	Result<DisconnectPacket> decoded = DisconnectPacket::Decode(0U, std::span<const uint8>(expected).subspan(2));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK(decoded.Value().reasonCode == ReasonCode::SessionTakenOver);
		VHAL_CHECK_EQ(decoded.Value().sessionExpiryInterval.value_or(0U), 300U);
		VHAL_CHECK_EQ(decoded.Value().serverReference.value_or(""), "s");
		VHAL_CHECK_EQ(decoded.Value().reasonString.value_or(""), "bye");
		VHAL_CHECK_EQ(decoded.Value().userProperties.GetSize(), 7U);
	}
}


static void DisconnectShortFormsWithRemainingLengthZeroAndOne() {
	// Remaining Length 0 is Normal disconnection with no properties, and the encoder writes that form for the defaults (section 3.14.2.1).
	DisconnectPacket normal;
	std::vector<uint8> buffer(2U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(normal.Encode(writer), ResultStatus::ok);
	VHAL_CHECK(buffer == std::vector<uint8>({ 0xE0U, 0x00U }));

	Result<DisconnectPacket> empty = DisconnectPacket::Decode(0U, std::span<const uint8>{});
	VHAL_CHECK(empty.IsOk());
	if (empty.IsOk()) {
		VHAL_CHECK(empty.Value().reasonCode == ReasonCode::NormalDisconnection);
		VHAL_CHECK(empty.Value().sessionExpiryInterval.has_value() == false);
	}

	// Remaining Length 1 is the reason code alone, with no Property Length (section 3.14.2.2.1).
	static constexpr std::array<uint8, 1> takenOver = { 0x8EU };
	Result<DisconnectPacket> reasonOnly = DisconnectPacket::Decode(0U, std::span<const uint8>(takenOver));
	VHAL_CHECK(reasonOnly.IsOk());
	if (reasonOnly.IsOk()) {
		VHAL_CHECK(reasonOnly.Value().reasonCode == ReasonCode::SessionTakenOver);
	}

	static constexpr std::array<uint8, 1> zeroReason = { 0x00U };
	Result<DisconnectPacket> zero = DisconnectPacket::Decode(0U, std::span<const uint8>(zeroReason));
	VHAL_CHECK(zero.IsOk());

	// A reason code with a Property Length of 0 is a packet with no properties (Remaining Length 2).
	ExpectDisconnectStatus(0U, { 0x80U, 0x00U }, ResultStatus::ok);

	// A reason code that is not one of DISCONNECT's (the 0x18 of AUTH), and a Remaining Length that is too long.
	ExpectDisconnectStatus(0U, { 0x18U }, ResultStatus::protocolError);
	ExpectDisconnectStatus(0U, { 0x00U, 0x05U, 0x1CU }, ResultStatus::invalidData);
}


static void RefusesTheRulesOfDisconnect() {
	// The flags are reserved and must be 0 (MQTT 3.14.1-1): a Malformed Packet.
	ExpectDisconnectStatus(0x01U, {}, ResultStatus::invalidData);
	// A Receive Maximum is not a DISCONNECT property (section 2.2.2.2).
	ExpectDisconnectStatus(0U, { 0x00U, 0x03U, 0x21U, 0x00U, 0x01U }, ResultStatus::invalidData);
	// A Reason String twice (section 2.2.2.2).
	ExpectDisconnectStatus(0U, { 0x00U, 0x08U, 0x1FU, 0x00U, 0x01U, 'a', 0x1FU, 0x00U, 0x01U, 'b' }, ResultStatus::protocolError);
	// A Property Length that runs past the body.
	ExpectDisconnectStatus(0U, { 0x00U, 0x05U, 0x1FU, 0x00U }, ResultStatus::invalidData);
}


static void DisconnectEncodeRefusesAReasonCodeThatDisconnectMayNotCarry() {
	// 0x18 is an AUTH reason code, so DISCONNECT may not carry it: Encode refuses it and writes nothing.
	DisconnectPacket packet;
	packet.reasonCode = ReasonCode::ContinueAuthentication;
	std::vector<uint8> buffer(4U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
}


// ---- AUTH ----

static void EncodesAndDecodesTheFullAuthentication() {
	AuthenticationPacket packet;
	packet.reasonCode = ReasonCode::ContinueAuthentication;
	packet.authenticationMethod = "scram";
	static constexpr std::array<uint8, 2> authData = { 0x01U, 0x02U };
	packet.authenticationData = std::span<const uint8>(authData);
	packet.reasonString = "go";
	packet.userProperties = UserPropertyView(std::span<const uint8>(KeyValueBytes));

	std::vector<uint8> expected = FullAuthenticationBytes();
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK(buffer == expected);

	Result<AuthenticationPacket> decoded = AuthenticationPacket::Decode(0U, std::span<const uint8>(expected).subspan(2));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK(decoded.Value().reasonCode == ReasonCode::ContinueAuthentication);
		VHAL_CHECK_EQ(decoded.Value().authenticationMethod.value_or(""), "scram");
		VHAL_CHECK_EQ(decoded.Value().authenticationData.value_or(std::span<const uint8>{}).size(), 2U);
		VHAL_CHECK_EQ(decoded.Value().reasonString.value_or(""), "go");
		VHAL_CHECK_EQ(decoded.Value().userProperties.GetSize(), 7U);
	}
}


static void AuthenticationShortFormsWithRemainingLengthZeroAndOne() {
	// Remaining Length 0 is Success with no properties (section 3.15.2.1), and the encoder writes that form for the defaults.
	AuthenticationPacket success;
	std::vector<uint8> buffer(2U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(success.Encode(writer), ResultStatus::ok);
	VHAL_CHECK(buffer == std::vector<uint8>({ 0xF0U, 0x00U }));

	Result<AuthenticationPacket> empty = AuthenticationPacket::Decode(0U, std::span<const uint8>{});
	VHAL_CHECK(empty.IsOk());
	if (empty.IsOk()) {
		VHAL_CHECK(empty.Value().reasonCode == ReasonCode::Success);
	}

	// Remaining Length 1 is not a form of AUTH: a Reason Code cannot be left alone, as section 3.15.2 gives the omission only for Success.
	ExpectAuthenticationStatus(0U, { 0x18U }, ResultStatus::invalidData);
	ExpectAuthenticationStatus(0U, { 0x00U }, ResultStatus::invalidData);
	// Reason 0x19 with no properties is a valid packet of Remaining Length 2.
	ExpectAuthenticationStatus(0U, { 0x19U, 0x00U }, ResultStatus::ok);
}


static void RefusesTheRulesOfAuthentication() {
	// The flags are reserved and must be 0 (MQTT 3.15.1-1): a Malformed Packet.
	ExpectAuthenticationStatus(0x01U, {}, ResultStatus::invalidData);
	// The reason codes of AUTH are 0x00, 0x18 and 0x19 (section 3.15.2.1): 0x80 is a Protocol Error.
	ExpectAuthenticationStatus(0U, { 0x80U, 0x00U }, ResultStatus::protocolError);
	// A Will Delay Interval is not an AUTH property.
	ExpectAuthenticationStatus(0U, { 0x18U, 0x05U, 0x18U, 0x00U, 0x00U, 0x00U, 0x0AU }, ResultStatus::invalidData);
	// A byte after the properties.
	ExpectAuthenticationStatus(0U, { 0x18U, 0x00U, 0xFFU }, ResultStatus::invalidData);
}


// ---- Reason codes ----

static void ReasonCodesOfEachPacketFollowSectionTwoFour() {
	// The values that a packet may carry are the rows of section 2.4 whose Packet column names it.
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x00U), PacketType::ConnectAcknowledge));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x00U), PacketType::Disconnect));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x00U), PacketType::SubscribeAcknowledge));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x00U), PacketType::Authenticate));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x00U), PacketType::Subscribe) == false);
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x81U), PacketType::ConnectAcknowledge));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x81U), PacketType::Publish) == false);
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x18U), PacketType::Authenticate));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x18U), PacketType::Disconnect) == false);
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x8FU), PacketType::SubscribeAcknowledge));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x8FU), PacketType::ConnectAcknowledge) == false);
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0xA2U), PacketType::Disconnect));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x92U), PacketType::PublishRelease));
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x92U), PacketType::PublishAcknowledge) == false);
	VHAL_CHECK(IsReasonCodeAllowed(static_cast<uint8>(0x03U), PacketType::Disconnect) == false);
	VHAL_CHECK(IsReasonCodeAllowed(ReasonCode::MalformedPacket, PacketType::Disconnect));
	VHAL_CHECK(IsReasonCodeAllowed(ReasonCode::ProtocolError, PacketType::ConnectAcknowledge));
}


// ---- PINGREQ and PINGRESP ----

static void PingPacketsAreTheSameInMqtt5() {
	std::vector<uint8> buffer(2U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(PingRequestPacket{}.Encode(writer), ResultStatus::ok);
	VHAL_CHECK(buffer == std::vector<uint8>({ 0xC0U, 0x00U }));

	std::vector<uint8> responseBuffer(2U, Sentinel);
	Writer responseWriter{ std::span<uint8>(responseBuffer) };
	VHAL_CHECK_EQ(PingResponsePacket{}.Encode(responseWriter), ResultStatus::ok);
	VHAL_CHECK(responseBuffer == std::vector<uint8>({ 0xD0U, 0x00U }));

	VHAL_CHECK_EQ(StatusOf(PingRequestPacket::Decode(0U, std::span<const uint8>{})), ResultStatus::ok);
	VHAL_CHECK_EQ(StatusOf(PingRequestPacket::Decode(0x01U, std::span<const uint8>{})), ResultStatus::protocolError);
	static constexpr std::array<uint8, 1> extra = { 0x00U };
	VHAL_CHECK_EQ(StatusOf(PingRequestPacket::Decode(0U, std::span<const uint8>(extra))), ResultStatus::invalidData);
	VHAL_CHECK_EQ(StatusOf(PingResponsePacket::Decode(0U, std::span<const uint8>{})), ResultStatus::ok);
	VHAL_CHECK_EQ(StatusOf(PingResponsePacket::Decode(0x02U, std::span<const uint8>{})), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(PingResponsePacket::Decode(0U, std::span<const uint8>(extra))), ResultStatus::invalidData);
}


int main() {
	EncodesTheFullConnectByteForByte();
	EncodesTheMinimalConnectByteForByte();
	DecodesTheFullConnectWithEveryField();
	DecodesTheMinimalConnectWithItsDefaults();
	AcceptsAPasswordWithoutAUserNameInMqtt5();
	RefusesTheValueRulesOfConnect();
	RefusesTheWillRulesOfConnect();
	RefusesTheStructureRulesOfConnect();
	DecodeOfAConnectBodyCutAtEveryLengthRefuses();
	EncodeRefusesInvalidFieldsAndFullBuffersWithoutWriting();
	EncodesAndDecodesTheFullConnectAcknowledge();
	EncodesTheMinimalConnectAcknowledge();
	RefusesTheRulesOfConnectAcknowledge();
	EncodeRefusesASessionPresentWithANonZeroCodeWithoutWriting();
	EncodesAndDecodesTheFullDisconnect();
	DisconnectShortFormsWithRemainingLengthZeroAndOne();
	RefusesTheRulesOfDisconnect();
	DisconnectEncodeRefusesAReasonCodeThatDisconnectMayNotCarry();
	EncodesAndDecodesTheFullAuthentication();
	AuthenticationShortFormsWithRemainingLengthZeroAndOne();
	RefusesTheRulesOfAuthentication();
	ReasonCodesOfEachPacketFollowSectionTwoFour();
	PingPacketsAreTheSameInMqtt5();
	return VhalCheck::Finish("TestVersion5ConnectPackets");
}
