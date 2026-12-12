// The CONNECT, CONNACK, PINGREQ, PINGRESP and DISCONNECT packets of MQTT 3.1.1 sections 3.1, 3.2, 3.12, 3.13 and 3.14: the byte-exact
// encodings, the round trips with every optional part on and off, each MUST rule of the connect flags and payload with its own failing
// case, the body cut short at every length, the trailing byte, the Encode refusals (which write nothing), and the refusal of Version5.
// The expected bytes are written out by hand from the layouts in the spec, not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>


using Mqtt::ConnectAcknowledgePacket;
using Mqtt::ConnectPacket;
using Mqtt::DisconnectPacket;
using Mqtt::FixedHeader;
using Mqtt::PingRequestPacket;
using Mqtt::PingResponsePacket;
using Mqtt::ProtocolVersion;
using Mqtt::QualityOfService;
using Mqtt::Will;
using Mqtt::Writer;


static constexpr uint8 Sentinel = 0xEEU;

// The optional parts that the examples and the round trips use: a Will with one byte of message, a password of two bytes.
static constexpr std::string_view WillTopicText = "t";
static constexpr std::array<uint8, 1> WillMessageBytes = { 0x6DU };
static constexpr std::string_view UserNameText = "u";
static constexpr std::array<uint8, 2> PasswordBytes = { 0xABU, 0xCDU };
static constexpr std::string_view ClientIdText = "c";

static constexpr std::array<bool, 2> BoolValues = { false, true };
static constexpr std::array<uint16, 3> KeepAliveValues = { 0U, 1U, 0xFFFFU };
static constexpr std::array<std::string_view, 2> ClientIdValues = { "", "client-1" };


// The payload of a CONNECT with only a client identifier "c" (MQTT 3.1.3.1).
static std::vector<uint8> ClientPayload() {
	return { 0x00, 0x01, 'c' };
}


// The body of a CONNECT with the given connect flags, a keep alive of 60 seconds, and the payload after the variable header.
static std::vector<uint8> ConnectBody(uint8 connectFlags, const std::vector<uint8>& payload) {
	std::vector<uint8> body = { 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x04, connectFlags, 0x00, 0x3C };
	body.insert(body.end(), payload.begin(), payload.end());
	return body;
}


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// True when every byte of the span is the value.
static bool IsFilledWith(std::span<const uint8> bytes, uint8 value) {
	for (uint8 byte : bytes) {
		if (byte != value) {
			return false;
		}
	}

	return true;
}


// Encodes a CONNECT into a buffer of exactly its size, and checks the bytes against the expected ones.
static void ExpectConnectBytes(const ConnectPacket& packet, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// Checks that two CONNECT packets hold the same fields, with the optional parts compared only when both sides have them.
static void ExpectSameConnect(const ConnectPacket& expected, const ConnectPacket& actual) {
	VHAL_CHECK(actual.version == expected.version);
	VHAL_CHECK(actual.cleanSession == expected.cleanSession);
	VHAL_CHECK_EQ(actual.keepAliveSeconds, expected.keepAliveSeconds);
	VHAL_CHECK(actual.clientIdentifier == expected.clientIdentifier);

	VHAL_CHECK(actual.will.has_value() == expected.will.has_value());
	if (expected.will.has_value() && actual.will.has_value()) {
		VHAL_CHECK(actual.will->topic == expected.will->topic);
		VHAL_CHECK(std::ranges::equal(actual.will->message, expected.will->message));
		VHAL_CHECK(actual.will->quality == expected.will->quality);
		VHAL_CHECK(actual.will->retain == expected.will->retain);
	}

	VHAL_CHECK(actual.userName.has_value() == expected.userName.has_value());
	if (expected.userName.has_value() && actual.userName.has_value()) {
		VHAL_CHECK(*actual.userName == *expected.userName);
	}

	VHAL_CHECK(actual.password.has_value() == expected.password.has_value());
	if (expected.password.has_value() && actual.password.has_value()) {
		VHAL_CHECK(std::ranges::equal(*actual.password, *expected.password));
	}
}


// Decodes a body and checks that the status is the expected error.
static void ExpectConnectDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<ConnectPacket> result = ConnectPacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Encodes a CONNECT into a buffer of the size it needs, then decodes the body that follows the fixed header, and checks that the
// decoded packet is the one that was encoded.
static void ExpectConnectRoundTrip(const ConnectPacket& packet) {
	Result<uint32> remainingLength = packet.GetRemainingLength();
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsErr()) {
		return;
	}

	std::size_t headerSize = FixedHeader::GetEncodedSize(remainingLength.Value());
	std::vector<uint8> buffer(headerSize + remainingLength.Value(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), buffer.size());
	VHAL_CHECK_EQ(buffer[0], 0x10);

	Result<ConnectPacket> decoded = ConnectPacket::Decode(0U, std::span<const uint8>(buffer).subspan(headerSize));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		ExpectSameConnect(packet, decoded.Value());
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Byte-exact encodings (MQTT 3.1.1 sections 3.1.1 to 3.1.3)

// The minimal CONNECT: clean session, no Will, no User Name, no Password, keep alive 60 seconds, and the client identifier "c".
static const std::vector<uint8> MinimalBytes = {
	0x10, 0x0D,
	0x00, 0x04, 'M', 'Q', 'T', 'T',
	0x04,
	0x02,
	0x00, 0x3C,
	0x00, 0x01, 'c'
};


// The CONNECT with every optional part: flags 0xEE (clean session, Will with QoS 1 and retain, Password, User Name), keep alive
// 0x0102, client "c", Will topic "t" with the message 0x6D, User Name "u", and Password 0xAB 0xCD.
static const std::vector<uint8> FullBytes = {
	0x10, 0x1A,
	0x00, 0x04, 'M', 'Q', 'T', 'T',
	0x04,
	0xEE,
	0x01, 0x02,
	0x00, 0x01, 'c',
	0x00, 0x01, 't',
	0x00, 0x01, 0x6D,
	0x00, 0x01, 'u',
	0x00, 0x02, 0xAB, 0xCD
};


// The CONNECT with clean session off, no keep alive, and the client identifier "c" only.
static const std::vector<uint8> CleanSessionOffBytes = {
	0x10, 0x0D,
	0x00, 0x04, 'M', 'Q', 'T', 'T',
	0x04,
	0x00,
	0x00, 0x00,
	0x00, 0x01, 'c'
};


// The CONNECT with a Will at QoS 2 without retain: flags 0x16 (clean session, Will, Will QoS 2), client "c", Will topic "t", message 0x6D.
static const std::vector<uint8> WillQosTwoBytes = {
	0x10, 0x13,
	0x00, 0x04, 'M', 'Q', 'T', 'T',
	0x04,
	0x16,
	0x00, 0x00,
	0x00, 0x01, 'c',
	0x00, 0x01, 't',
	0x00, 0x01, 0x6D
};


static ConnectPacket MinimalPacket() {
	ConnectPacket packet;
	packet.clientIdentifier = ClientIdText;
	packet.keepAliveSeconds = 60U;
	return packet;
}


static ConnectPacket FullPacket() {
	ConnectPacket packet;
	packet.cleanSession = true;
	packet.keepAliveSeconds = 0x0102U;
	packet.clientIdentifier = ClientIdText;
	packet.will = Will{ WillTopicText, std::span<const uint8>(WillMessageBytes), QualityOfService::AtLeastOnce, true };
	packet.userName = UserNameText;
	packet.password = std::span<const uint8>(PasswordBytes);
	return packet;
}


static void EncodesTheMinimalConnectByteForByte() {
	ExpectConnectBytes(MinimalPacket(), MinimalBytes);
}


static void EncodesTheFullConnectByteForByte() {
	ExpectConnectBytes(FullPacket(), FullBytes);
}


static void EncodesTheCleanSessionOffConnectByteForByte() {
	ConnectPacket packet;
	packet.cleanSession = false;
	packet.clientIdentifier = ClientIdText;
	ExpectConnectBytes(packet, CleanSessionOffBytes);
}


static void EncodesTheWillQosTwoConnectByteForByte() {
	ConnectPacket packet;
	packet.clientIdentifier = ClientIdText;
	packet.will = Will{ WillTopicText, std::span<const uint8>(WillMessageBytes), QualityOfService::ExactlyOnce, false };
	ExpectConnectBytes(packet, WillQosTwoBytes);
}


static void DecodesTheExampleBytes() {
	std::span<const uint8> minimalBody = std::span<const uint8>(MinimalBytes).subspan(2);
	Result<ConnectPacket> minimal = ConnectPacket::Decode(0U, minimalBody);
	VHAL_CHECK(minimal.IsOk());
	if (minimal.IsOk()) {
		ExpectSameConnect(MinimalPacket(), minimal.Value());
	}

	std::span<const uint8> fullBody = std::span<const uint8>(FullBytes).subspan(2);
	Result<ConnectPacket> full = ConnectPacket::Decode(0U, fullBody);
	VHAL_CHECK(full.IsOk());
	if (full.IsOk()) {
		ExpectSameConnect(FullPacket(), full.Value());
		VHAL_CHECK(full.Value().version == ProtocolVersion::Version311);
	}

	std::span<const uint8> willBody = std::span<const uint8>(WillQosTwoBytes).subspan(2);
	Result<ConnectPacket> willQos = ConnectPacket::Decode(0U, willBody);
	VHAL_CHECK(willQos.IsOk());
	if (willQos.IsOk()) {
		VHAL_CHECK(willQos.Value().will.has_value());
		VHAL_CHECK(willQos.Value().will->quality == QualityOfService::ExactlyOnce);
		VHAL_CHECK(!willQos.Value().will->retain);
	}
}


static void ReportsTheRemainingLengthOfTheExamples() {
	Result<uint32> minimal = MinimalPacket().GetRemainingLength();
	VHAL_CHECK(minimal.IsOk());
	VHAL_CHECK_EQ(minimal.Value(), 13U);

	Result<uint32> full = FullPacket().GetRemainingLength();
	VHAL_CHECK(full.IsOk());
	VHAL_CHECK_EQ(full.Value(), 26U);
}


// ---------------------------------------------------------------------------------------------------------------------
// Round trips: every optional part on and off

static void RoundTripsEveryCombinationOfTheOptionalParts() {
	for (bool willOn : BoolValues) {
		for (uint8 willQos = 0U; willQos <= 2U; willQos++) {
			for (bool willRetain : BoolValues) {
				if (!willOn && (willQos != 0U || willRetain)) {
					continue;
				}

				for (bool userOn : BoolValues) {
					for (bool passwordOn : BoolValues) {
						if (passwordOn && !userOn) {
							continue;
						}

						for (bool clean : BoolValues) {
							for (uint16 keepAlive : KeepAliveValues) {
								for (std::string_view clientId : ClientIdValues) {
									ConnectPacket packet;
									packet.cleanSession = clean;
									packet.keepAliveSeconds = keepAlive;
									packet.clientIdentifier = clientId;
									if (willOn) {
										packet.will = Will{ WillTopicText, std::span<const uint8>(WillMessageBytes), static_cast<QualityOfService>(willQos), willRetain };
									}

									if (userOn) {
										packet.userName = UserNameText;
									}

									if (passwordOn) {
										packet.password = std::span<const uint8>(PasswordBytes);
									}

									ExpectConnectRoundTrip(packet);
								}
							}
						}
					}
				}
			}
		}
	}
}


static void RoundTripsAnEmptyWillMessageAndAnEmptyPassword() {
	ConnectPacket packet;
	packet.clientIdentifier = ClientIdText;
	packet.will = Will{ WillTopicText, std::span<const uint8>(), QualityOfService::AtMostOnce, false };
	packet.userName = std::string_view("");
	packet.password = std::span<const uint8>();
	ExpectConnectRoundTrip(packet);
}


// ---------------------------------------------------------------------------------------------------------------------
// Decode: the MUST rules of the connect flags and the payload (MQTT 3.1.2 and 3.1.3). Each case breaks one rule.

static void DecodeRefusesTheReservedConnectFlag() {
	// MQTT 3.1.2.3, MQTT-3.1.2-3: the reserved bit must be 0 and the server disconnects the client otherwise.
	ExpectConnectDecodeStatus(0U, ConnectBody(0x03U, ClientPayload()), ResultStatus::protocolError);
}


static void DecodeRefusesAWillQosWithoutAWill() {
	// MQTT 3.1.2.5 and 3.1.2.6, MQTT-3.1.2-11 and MQTT-3.1.2-13: without a Will, the Will QoS must be 0.
	ExpectConnectDecodeStatus(0U, ConnectBody(0x08U, ClientPayload()), ResultStatus::protocolError);
	ExpectConnectDecodeStatus(0U, ConnectBody(0x10U, ClientPayload()), ResultStatus::protocolError);
}


static void DecodeRefusesAWillRetainWithoutAWill() {
	// MQTT 3.1.2.7, MQTT-3.1.2-15: without a Will, the Will Retain must be 0.
	ExpectConnectDecodeStatus(0U, ConnectBody(0x20U, ClientPayload()), ResultStatus::protocolError);
}


static void DecodeRefusesAWillQosOfThree() {
	// MQTT 3.1.2.6, MQTT-3.1.2-14: with a Will, the Will QoS must not be 3.
	std::vector<uint8> payload = { 0x00, 0x01, 'c', 0x00, 0x01, 't', 0x00, 0x01, 0x01 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x1CU, payload), ResultStatus::protocolError);
}


static void DecodeRefusesAPasswordWithoutAUserName() {
	// MQTT 3.1.2.9, MQTT-3.1.2-22: without a User Name, the Password Flag must be 0.
	std::vector<uint8> payload = { 0x00, 0x01, 'c', 0x00, 0x01, 0xAB };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x42U, payload), ResultStatus::protocolError);
}


static void DecodeRefusesAWillTopicWithAWildcard() {
	// MQTT 3.1.3.2 and 4.7.1: a Will Topic is a Topic Name, which has no wildcard.
	std::vector<uint8> plus = { 0x00, 0x01, 'c', 0x00, 0x03, 'a', '/', '+', 0x00, 0x00 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x06U, plus), ResultStatus::protocolError);

	std::vector<uint8> hash = { 0x00, 0x01, 'c', 0x00, 0x03, 'a', '/', '#', 0x00, 0x00 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x06U, hash), ResultStatus::protocolError);
}


static void DecodeRefusesAnEmptyWillTopic() {
	// MQTT 3.1.3.2 and 4.7.3: a Topic Name has at least one character.
	std::vector<uint8> payload = { 0x00, 0x01, 'c', 0x00, 0x00, 0x00, 0x00 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x06U, payload), ResultStatus::protocolError);
}


static void DecodeRefusesAnUnknownProtocolName() {
	// MQTT 3.1.2.1: a protocol name other than "MQTT" is refused, here with protocolError.
	std::vector<uint8> body = { 0x00, 0x06, 'M', 'Q', 'I', 's', 'd', 'p', 0x03, 0x02, 0x00, 0x3C, 0x00, 0x01, 'c' };
	ExpectConnectDecodeStatus(0U, body, ResultStatus::protocolError);
}


static void DecodeReturnsNotSupportedForAnUnknownProtocolLevel() {
	// MQTT 3.1.2.2, MQTT-3.1.2-2: a level the server does not support is answered with code 0x01. The decode reports notSupported.
	std::vector<uint8> levelThree = { 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x03, 0x02, 0x00, 0x3C, 0x00, 0x01, 'c' };
	ExpectConnectDecodeStatus(0U, levelThree, ResultStatus::notSupported);

	std::vector<uint8> levelFive = { 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x05, 0x02, 0x00, 0x3C, 0x00, 0x01, 'c' };
	ExpectConnectDecodeStatus(0U, levelFive, ResultStatus::notSupported);

	std::vector<uint8> levelZero = { 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x00, 0x02, 0x00, 0x3C, 0x00, 0x01, 'c' };
	ExpectConnectDecodeStatus(0U, levelZero, ResultStatus::notSupported);
}


static void DecodeRefusesAClientIdentifierWithANullCharacter() {
	// MQTT 1.5.3, MQTT 3.1.3.1: the client identifier is a UTF-8 string, which has no U+0000.
	std::vector<uint8> payload = { 0x00, 0x02, 'a', 0x00 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x02U, payload), ResultStatus::invalidData);
}


static void DecodeRefusesAClientIdentifierThatIsNotUtf8() {
	// MQTT 3.1.3.1 and 1.5.3: a byte that is not UTF-8, and an encoded surrogate.
	std::vector<uint8> stray = { 0x00, 0x01, 0xFF };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x02U, stray), ResultStatus::invalidData);

	std::vector<uint8> surrogate = { 0x00, 0x03, 0xED, 0xA0, 0x80 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x02U, surrogate), ResultStatus::invalidData);
}


static void DecodeRefusesAWillTopicThatIsNotUtf8() {
	// MQTT 3.1.3.2 and 1.5.3: the Will Topic is a UTF-8 string.
	std::vector<uint8> payload = { 0x00, 0x01, 'c', 0x00, 0x01, 0xFF, 0x00, 0x00 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x06U, payload), ResultStatus::invalidData);
}


static void DecodeRefusesAUserNameThatIsNotUtf8() {
	// MQTT 3.1.3.4 and 1.5.3: the User Name is a UTF-8 string.
	std::vector<uint8> payload = { 0x00, 0x01, 'c', 0x00, 0x02, 0xC3, 0x28 };
	ExpectConnectDecodeStatus(0U, ConnectBody(0x82U, payload), ResultStatus::invalidData);
}


static void DecodeRefusesAProtocolNameThatIsNotUtf8() {
	// MQTT 3.1.2.1 and 1.5.3: the protocol name is a UTF-8 string.
	std::vector<uint8> body = { 0x00, 0x01, 0xFF, 0x04, 0x02, 0x00, 0x3C, 0x00, 0x01, 'c' };
	ExpectConnectDecodeStatus(0U, body, ResultStatus::invalidData);
}


static void DecodeRefusesFixedHeaderFlagsThatAreNotZero() {
	// MQTT 3.1.1 section 2.2.2: the flags of CONNECT are 0.
	ExpectConnectDecodeStatus(0x02U, ConnectBody(0x02U, ClientPayload()), ResultStatus::protocolError);
}


static void DecodeAcceptsTheWillWithNoMessage() {
	// MQTT 3.1.3.3: the Will Message is binary data, and an empty one is allowed.
	std::vector<uint8> payload = { 0x00, 0x01, 'c', 0x00, 0x01, 't', 0x00, 0x00 };
	std::vector<uint8> body = ConnectBody(0x04U, payload);
	Result<ConnectPacket> result = ConnectPacket::Decode(0U, std::span<const uint8>(body));
	VHAL_CHECK(result.IsOk());
	if (result.IsOk()) {
		VHAL_CHECK(result.Value().will.has_value());
		VHAL_CHECK_EQ(result.Value().will->message.size(), 0U);
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Decode: a body that is short, or has a byte after the payload

static void DecodeRefusesEveryShortBody() {
	const std::vector<std::vector<uint8>> bodies = {
		std::vector<uint8>(MinimalBytes.begin() + 2, MinimalBytes.end()),
		std::vector<uint8>(FullBytes.begin() + 2, FullBytes.end()),
		std::vector<uint8>(WillQosTwoBytes.begin() + 2, WillQosTwoBytes.end())
	};

	for (const std::vector<uint8>& body : bodies) {
		for (std::size_t length = 0; length < body.size(); length++) {
			ExpectConnectDecodeStatus(0U, std::vector<uint8>(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(length)), ResultStatus::invalidData);
		}

		ExpectConnectDecodeStatus(0U, body, ResultStatus::ok);
	}
}


static void DecodeRefusesATrailingByte() {
	const std::vector<std::vector<uint8>> bodies = {
		std::vector<uint8>(MinimalBytes.begin() + 2, MinimalBytes.end()),
		std::vector<uint8>(FullBytes.begin() + 2, FullBytes.end()),
		std::vector<uint8>(WillQosTwoBytes.begin() + 2, WillQosTwoBytes.end())
	};

	for (std::vector<uint8> body : bodies) {
		body.push_back(0x00);
		ExpectConnectDecodeStatus(0U, body, ResultStatus::invalidData);
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Encode: the refusals write nothing, and Version5 is refused

static void EncodeRefusesInvalidFieldsWithoutWriting() {
	std::array<uint8, 200> buffer{};

	std::string withNull = "a";
	withNull.push_back('\0');
	ConnectPacket nullId;
	nullId.clientIdentifier = withNull;
	buffer.fill(Sentinel);
	Writer nullWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(nullId.Encode(nullWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(nullWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	std::string longId(65536, 'a');
	ConnectPacket longIdPacket;
	longIdPacket.clientIdentifier = longId;
	buffer.fill(Sentinel);
	Writer longWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(longIdPacket.Encode(longWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(longWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	ConnectPacket wildcardTopic;
	wildcardTopic.clientIdentifier = ClientIdText;
	wildcardTopic.will = Will{ std::string_view("a/#"), std::span<const uint8>(), QualityOfService::AtMostOnce, false };
	buffer.fill(Sentinel);
	Writer wildcardWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(wildcardTopic.Encode(wildcardWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(wildcardWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	ConnectPacket badQos;
	badQos.clientIdentifier = ClientIdText;
	badQos.will = Will{ WillTopicText, std::span<const uint8>(), static_cast<QualityOfService>(3U), false };
	buffer.fill(Sentinel);
	Writer qosWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(badQos.Encode(qosWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(qosWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	ConnectPacket passwordOnly;
	passwordOnly.clientIdentifier = ClientIdText;
	passwordOnly.password = std::span<const uint8>(PasswordBytes);
	buffer.fill(Sentinel);
	Writer passwordWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(passwordOnly.Encode(passwordWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(passwordWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	std::string longUser(65536, 'u');
	ConnectPacket longUserPacket;
	longUserPacket.clientIdentifier = ClientIdText;
	longUserPacket.userName = std::string_view(longUser);
	buffer.fill(Sentinel);
	Writer userWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(longUserPacket.Encode(userWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(userWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	std::vector<uint8> longMessage(65536, 0x01U);
	ConnectPacket longMessagePacket;
	longMessagePacket.clientIdentifier = ClientIdText;
	longMessagePacket.will = Will{ WillTopicText, std::span<const uint8>(longMessage), QualityOfService::AtMostOnce, false };
	buffer.fill(Sentinel);
	Writer messageWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(longMessagePacket.Encode(messageWriter), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(messageWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	std::vector<uint8> longPassword(65536, 0x02U);
	ConnectPacket longPasswordPacket;
	longPasswordPacket.clientIdentifier = ClientIdText;
	longPasswordPacket.userName = UserNameText;
	longPasswordPacket.password = std::span<const uint8>(longPassword);
	buffer.fill(Sentinel);
	Writer passwordLengthWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(longPasswordPacket.Encode(passwordLengthWriter), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(passwordLengthWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


static void EncodeAndLengthRefuseVersion5() {
	ConnectPacket packet = MinimalPacket();
	packet.version = ProtocolVersion::Version5;

	Result<uint32> length = packet.GetRemainingLength();
	VHAL_CHECK(length.IsErr());
	VHAL_CHECK_EQ(StatusOf(length), ResultStatus::notSupported);

	std::array<uint8, 32> buffer{};
	buffer.fill(Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(writer.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


static void EncodeWritesNothingWhenThePacketDoesNotFit() {
	// The full packet is 28 bytes: the fixed header of two bytes, then 26 bytes of body.
	const ConnectPacket packet = FullPacket();
	for (std::size_t bufferSize = 0; bufferSize < FullBytes.size(); bufferSize++) {
		std::vector<uint8> buffer(bufferSize + 1U, Sentinel);
		Writer writer{ std::span<uint8>(buffer).first(bufferSize) };
		VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::bufferOverflow);
		VHAL_CHECK_EQ(writer.GetSize(), 0);
		VHAL_CHECK_EQ(buffer.back(), Sentinel);
		VHAL_CHECK(IsFilledWith(std::span<const uint8>(buffer).first(bufferSize), Sentinel));
	}

	std::vector<uint8> exact(FullBytes.size(), Sentinel);
	Writer exactWriter{ std::span<uint8>(exact) };
	VHAL_CHECK_EQ(packet.Encode(exactWriter), ResultStatus::ok);
	VHAL_CHECK(exact == FullBytes);
}


// ---------------------------------------------------------------------------------------------------------------------
// CONNACK (MQTT 3.1.1 section 3.2)

static void EncodesConnectAcknowledgeByteForByte() {
	// Session Present, the return code, and the four bytes of the packet written out from the layout of MQTT 3.1.1 section 3.2.
	struct AcknowledgeCase {
		bool sessionPresent;
		uint8 code;
		std::array<uint8, 4> bytes;
	};

	static constexpr std::array<AcknowledgeCase, 4> Cases = {
		AcknowledgeCase{ false, 0U, { 0x20, 0x02, 0x00, 0x00 } },
		AcknowledgeCase{ true, 0U, { 0x20, 0x02, 0x01, 0x00 } },
		AcknowledgeCase{ false, 5U, { 0x20, 0x02, 0x00, 0x05 } },
		AcknowledgeCase{ false, 1U, { 0x20, 0x02, 0x00, 0x01 } }
	};

	for (const AcknowledgeCase& row : Cases) {
		std::array<uint8, 4> buffer{};
		Writer writer{ std::span<uint8>(buffer) };
		ConnectAcknowledgePacket packet;
		packet.sessionPresent = row.sessionPresent;
		packet.code = row.code;
		VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), ResultStatus::ok);
		VHAL_CHECK_EQ(writer.GetSize(), 4);
		VHAL_CHECK(buffer == row.bytes);
	}
}


static void DecodesConnectAcknowledgeAndKeepsEveryCode() {
	std::vector<uint8> present = { 0x01, 0x00 };
	Result<ConnectAcknowledgePacket> decoded = ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(present));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK(decoded.Value().sessionPresent);
		VHAL_CHECK_EQ(decoded.Value().code, 0U);
	}

	// Codes 0 to 5 are the return codes of MQTT 3.1.1, and 6 to 255 are reserved. Decode keeps a reserved code as it is.
	for (uint16 code = 0U; code <= 255U; code++) {
		std::vector<uint8> body = { 0x00, static_cast<uint8>(code) };
		Result<ConnectAcknowledgePacket> result = ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(body));
		VHAL_CHECK(result.IsOk());
		if (result.IsOk()) {
			VHAL_CHECK_EQ(result.Value().code, static_cast<uint8>(code));
			VHAL_CHECK(!result.Value().sessionPresent);
		}
	}
}


static void DecodeRefusesConnectAcknowledgeReservedBits() {
	// MQTT 3.2.2: bits 7 to 1 of the Connect Acknowledge Flags are reserved and must be 0.
	std::vector<uint8> bitOne = { 0x02, 0x00 };
	std::vector<uint8> highBit = { 0x80, 0x00 };
	std::vector<uint8> allReserved = { 0xFE, 0x00 };
	std::vector<uint8> reservedWithSession = { 0x03, 0x00 };
	for (const std::vector<uint8>& body : { bitOne, highBit, allReserved, reservedWithSession }) {
		Result<ConnectAcknowledgePacket> result = ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(body));
		VHAL_CHECK_EQ(StatusOf(result), ResultStatus::protocolError);
	}
}


static void DecodeRefusesSessionPresentWithANonZeroCode() {
	// MQTT 3.2.2.2, MQTT-3.2.2-4: a non-zero return code is sent with Session Present set to 0.
	std::vector<uint8> unacceptableVersion = { 0x01, 0x01 };
	std::vector<uint8> refused = { 0x01, 0x05 };
	VHAL_CHECK_EQ(StatusOf(ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(unacceptableVersion))), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(refused))), ResultStatus::protocolError);
}


static void DecodeRefusesAConnectAcknowledgeBodyOfTheWrongLength() {
	std::vector<uint8> full = { 0x01, 0x00 };
	for (std::size_t length = 0; length < full.size(); length++) {
		std::vector<uint8> body(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(length));
		VHAL_CHECK_EQ(StatusOf(ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(body))), ResultStatus::invalidData);
	}

	std::vector<uint8> trailing = { 0x00, 0x00, 0x00 };
	VHAL_CHECK_EQ(StatusOf(ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(trailing))), ResultStatus::invalidData);
}


static void ConnectAcknowledgeRefusesFlagsAndVersion5() {
	std::vector<uint8> body = { 0x00, 0x00 };
	VHAL_CHECK_EQ(StatusOf(ConnectAcknowledgePacket::Decode(ProtocolVersion::Version311, 0x01U, std::span<const uint8>(body))), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(ConnectAcknowledgePacket::Decode(ProtocolVersion::Version5, 0U, std::span<const uint8>(body))), ResultStatus::notSupported);

	ConnectAcknowledgePacket packet;
	Result<uint32> length = packet.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(length.IsOk());
	VHAL_CHECK_EQ(length.Value(), 2U);
	VHAL_CHECK_EQ(StatusOf(packet.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);

	std::array<uint8, 8> buffer{};
	buffer.fill(Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(writer.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


static void EncodeConnectAcknowledgeRefusesInvalidFieldsWithoutWriting() {
	std::array<uint8, 8> buffer{};

	buffer.fill(Sentinel);
	Writer presentWriter{ std::span<uint8>(buffer) };
	ConnectAcknowledgePacket presentWithCode;
	presentWithCode.sessionPresent = true;
	presentWithCode.code = 1U;
	VHAL_CHECK_EQ(presentWithCode.Encode(ProtocolVersion::Version311, presentWriter), ResultStatus::invalidData);
	VHAL_CHECK_EQ(presentWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	buffer.fill(Sentinel);
	Writer codeWriter{ std::span<uint8>(buffer) };
	ConnectAcknowledgePacket reservedCode;
	reservedCode.code = 6U;
	VHAL_CHECK_EQ(reservedCode.Encode(ProtocolVersion::Version311, codeWriter), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(codeWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));

	// GetRemainingLength refuses the same fields that Encode refuses, as the other packets do.
	Result<uint32> presentLength = presentWithCode.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(presentLength.IsErr());
	VHAL_CHECK_EQ(presentLength.Error(), ResultStatus::invalidData);
	Result<uint32> reservedLength = reservedCode.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(reservedLength.IsErr());
	VHAL_CHECK_EQ(reservedLength.Error(), ResultStatus::outOfRange);
}


static void EncodeConnectAcknowledgeWritesNothingWhenItDoesNotFit() {
	ConnectAcknowledgePacket packet;
	packet.code = 0U;
	for (std::size_t bufferSize = 0; bufferSize < 4; bufferSize++) {
		std::array<uint8, 4> buffer{};
		buffer.fill(Sentinel);
		Writer writer{ std::span<uint8>(buffer).first(bufferSize) };
		VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), ResultStatus::bufferOverflow);
		VHAL_CHECK_EQ(writer.GetSize(), 0);
		VHAL_CHECK(IsFilledWith(buffer, Sentinel));
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// PINGREQ, PINGRESP and DISCONNECT (MQTT 3.1.1 sections 3.12, 3.13 and 3.14)

static void EncodesThePingAndDisconnectBytes() {
	std::array<uint8, 2> buffer{};

	Writer pingRequestWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(PingRequestPacket{}.Encode(ProtocolVersion::Version311, pingRequestWriter), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0xC0 && buffer[1] == 0x00);

	Writer pingResponseWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(PingResponsePacket{}.Encode(ProtocolVersion::Version311, pingResponseWriter), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0xD0 && buffer[1] == 0x00);

	Writer disconnectWriter{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(DisconnectPacket{}.Encode(ProtocolVersion::Version311, disconnectWriter), ResultStatus::ok);
	VHAL_CHECK(buffer[0] == 0xE0 && buffer[1] == 0x00);
}


static void EncodesThePingAndDisconnectWithNoBytesWhenItDoesNotFit() {
	std::array<uint8, 2> buffer{};
	buffer.fill(Sentinel);

	Writer pingRequestWriter{ std::span<uint8>(buffer).first(1) };
	VHAL_CHECK_EQ(PingRequestPacket{}.Encode(ProtocolVersion::Version311, pingRequestWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(pingRequestWriter.GetSize(), 0);

	Writer pingResponseWriter{ std::span<uint8>(buffer).first(1) };
	VHAL_CHECK_EQ(PingResponsePacket{}.Encode(ProtocolVersion::Version311, pingResponseWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(pingResponseWriter.GetSize(), 0);

	Writer disconnectWriter{ std::span<uint8>(buffer).first(1) };
	VHAL_CHECK_EQ(DisconnectPacket{}.Encode(ProtocolVersion::Version311, disconnectWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(disconnectWriter.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


static void DecodesEmptyPingAndDisconnectBodies() {
	std::span<const uint8> empty;
	VHAL_CHECK(PingRequestPacket::Decode(ProtocolVersion::Version311, 0U, empty).IsOk());
	VHAL_CHECK(PingResponsePacket::Decode(ProtocolVersion::Version311, 0U, empty).IsOk());
	VHAL_CHECK(DisconnectPacket::Decode(ProtocolVersion::Version311, 0U, empty).IsOk());
}


static void DecodeRefusesAPingOrDisconnectBodyOrFlags() {
	std::vector<uint8> body = { 0x00 };
	VHAL_CHECK_EQ(StatusOf(PingRequestPacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(body))), ResultStatus::invalidData);
	VHAL_CHECK_EQ(StatusOf(PingResponsePacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(body))), ResultStatus::invalidData);
	VHAL_CHECK_EQ(StatusOf(DisconnectPacket::Decode(ProtocolVersion::Version311, 0U, std::span<const uint8>(body))), ResultStatus::invalidData);

	std::span<const uint8> empty;
	VHAL_CHECK_EQ(StatusOf(PingRequestPacket::Decode(ProtocolVersion::Version311, 0x01U, empty)), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(PingResponsePacket::Decode(ProtocolVersion::Version311, 0x0FU, empty)), ResultStatus::protocolError);
	VHAL_CHECK_EQ(StatusOf(DisconnectPacket::Decode(ProtocolVersion::Version311, 0x01U, empty)), ResultStatus::protocolError);
}


static void PingAndDisconnectRefuseVersion5() {
	std::span<const uint8> empty;
	VHAL_CHECK_EQ(StatusOf(PingRequestPacket::Decode(ProtocolVersion::Version5, 0U, empty)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(StatusOf(PingResponsePacket::Decode(ProtocolVersion::Version5, 0U, empty)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(StatusOf(DisconnectPacket::Decode(ProtocolVersion::Version5, 0U, empty)), ResultStatus::notSupported);

	std::array<uint8, 2> buffer{};
	buffer.fill(Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(PingRequestPacket{}.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(PingResponsePacket{}.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(DisconnectPacket{}.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(writer.GetSize(), 0);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
	VHAL_CHECK_EQ(StatusOf(PingRequestPacket{}.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(StatusOf(DisconnectPacket{}.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);
	VHAL_CHECK(PingResponsePacket{}.GetRemainingLength(ProtocolVersion::Version311).IsOk());
}


int main() {
	EncodesTheMinimalConnectByteForByte();
	EncodesTheFullConnectByteForByte();
	EncodesTheCleanSessionOffConnectByteForByte();
	EncodesTheWillQosTwoConnectByteForByte();
	DecodesTheExampleBytes();
	ReportsTheRemainingLengthOfTheExamples();
	RoundTripsEveryCombinationOfTheOptionalParts();
	RoundTripsAnEmptyWillMessageAndAnEmptyPassword();
	DecodeRefusesTheReservedConnectFlag();
	DecodeRefusesAWillQosWithoutAWill();
	DecodeRefusesAWillRetainWithoutAWill();
	DecodeRefusesAWillQosOfThree();
	DecodeRefusesAPasswordWithoutAUserName();
	DecodeRefusesAWillTopicWithAWildcard();
	DecodeRefusesAnEmptyWillTopic();
	DecodeRefusesAnUnknownProtocolName();
	DecodeReturnsNotSupportedForAnUnknownProtocolLevel();
	DecodeRefusesAClientIdentifierWithANullCharacter();
	DecodeRefusesAClientIdentifierThatIsNotUtf8();
	DecodeRefusesAWillTopicThatIsNotUtf8();
	DecodeRefusesAUserNameThatIsNotUtf8();
	DecodeRefusesAProtocolNameThatIsNotUtf8();
	DecodeRefusesFixedHeaderFlagsThatAreNotZero();
	DecodeAcceptsTheWillWithNoMessage();
	DecodeRefusesEveryShortBody();
	DecodeRefusesATrailingByte();
	EncodeRefusesInvalidFieldsWithoutWriting();
	EncodeAndLengthRefuseVersion5();
	EncodeWritesNothingWhenThePacketDoesNotFit();
	EncodesConnectAcknowledgeByteForByte();
	DecodesConnectAcknowledgeAndKeepsEveryCode();
	DecodeRefusesConnectAcknowledgeReservedBits();
	DecodeRefusesSessionPresentWithANonZeroCode();
	DecodeRefusesAConnectAcknowledgeBodyOfTheWrongLength();
	ConnectAcknowledgeRefusesFlagsAndVersion5();
	EncodeConnectAcknowledgeRefusesInvalidFieldsWithoutWriting();
	EncodeConnectAcknowledgeWritesNothingWhenItDoesNotFit();
	EncodesThePingAndDisconnectBytes();
	EncodesThePingAndDisconnectWithNoBytesWhenItDoesNotFit();
	DecodesEmptyPingAndDisconnectBodies();
	DecodeRefusesAPingOrDisconnectBodyOrFlags();
	PingAndDisconnectRefuseVersion5();
	return VhalCheck::Finish("TestConnectPacket");
}
