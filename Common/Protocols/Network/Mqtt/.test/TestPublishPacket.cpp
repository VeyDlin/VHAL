// The PUBLISH, PUBACK, PUBREC, PUBREL and PUBCOMP packets of MQTT 3.1.1 sections 3.3 to 3.7: the byte-exact encodings, the round trips
// over every QoS, RETAIN and DUP combination, EncodeHead followed by the payload, each MUST rule with its own failing case in Decode and in
// Encode, the body cut short at every length, the Encode refusals (which write nothing), and the refusal of Version5. The expected bytes
// are written out by hand from the layouts in the spec, not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PublishPacket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>


using Mqtt::FixedHeader;
using Mqtt::MaxVariableByteInteger;
using Mqtt::PacketType;
using Mqtt::ProtocolVersion;
using Mqtt::PublishPacket;
using Mqtt::PublishResponsePacket;
using Mqtt::QualityOfService;
using Mqtt::Reader;
using Mqtt::Writer;


static constexpr uint8 Sentinel = 0xEEU;
static constexpr ProtocolVersion Version311 = ProtocolVersion::Version311;
static constexpr std::string_view TopicText = "a";
static constexpr uint8 HugePayloadByte = 0x00U;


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


// Encodes a PUBLISH into a buffer of exactly the size it needs, and returns the buffer.
static std::vector<uint8> EncodeToVector(const PublishPacket& packet) {
	Result<uint32> remainingLength = packet.GetRemainingLength(Version311);
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsErr()) {
		return {};
	}

	std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
	std::vector<uint8> buffer(packetSize, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), packetSize);
	return buffer;
}


// Encodes a PUBLISH into a buffer of exactly the expected size, and checks the bytes against the expected ones.
static void ExpectPublishBytes(const PublishPacket& packet, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// Encodes a PUBLISH into a buffer that is too small by one byte, and checks that it is refused with the expected status and that no
// byte is written.
static void ExpectEncodeRefusesWithoutWriting(const PublishPacket& packet, ResultStatus expected) {
	std::vector<uint8> buffer(64U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), expected);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


// Decodes a whole PUBLISH packet, from its first byte: the fixed header gives the flags and the Remaining Length, and the rest is the
// body. The Remaining Length must match the body, or the packet is invalidData.
static Result<PublishPacket> DecodeWholePublish(std::span<const uint8> packetBytes) {
	Reader reader{ packetBytes };
	Result<uint8> firstByte = reader.ReadByte();
	if (firstByte.IsErr()) {
		return ResultStatus::invalidData;
	}

	Result<uint32> remainingLength = reader.ReadVariableByteInteger();
	if (remainingLength.IsErr()) {
		return ResultStatus::invalidData;
	}

	std::span<const uint8> body = packetBytes.last(reader.GetRemaining());
	if (remainingLength.Value() != body.size()) {
		return ResultStatus::invalidData;
	}

	return PublishPacket::Decode(Version311, static_cast<uint8>(firstByte.Value() & 0x0FU), body);
}


// Checks that two PUBLISH packets hold the same fields.
static void ExpectSamePublish(const PublishPacket& expected, const PublishPacket& actual) {
	VHAL_CHECK(actual.topic == expected.topic);
	VHAL_CHECK(std::ranges::equal(actual.payload, expected.payload));
	VHAL_CHECK(actual.quality == expected.quality);
	VHAL_CHECK(actual.retain == expected.retain);
	VHAL_CHECK(actual.duplicate == expected.duplicate);
	VHAL_CHECK_EQ(actual.packetIdentifier, expected.packetIdentifier);
}


// Decodes a body with the given flags and checks the status.
static void ExpectPublishDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<PublishPacket> result = PublishPacket::Decode(Version311, flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Encodes a PUBLISH, decodes the bytes back, and checks that the decoded packet is the one that was encoded.
static void ExpectPublishRoundTrip(const PublishPacket& packet) {
	std::vector<uint8> bytes = EncodeToVector(packet);
	Result<PublishPacket> decoded = DecodeWholePublish(std::span<const uint8>(bytes));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		ExpectSamePublish(packet, decoded.Value());
	}
}


// EncodeHead writes the head; the payload bytes after it must give exactly the bytes of Encode.
static void ExpectHeadThenPayloadMatchesEncode(const PublishPacket& packet) {
	std::vector<uint8> whole = EncodeToVector(packet);
	std::size_t headSize = whole.size() - packet.payload.size();

	std::vector<uint8> buffer(headSize, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.EncodeHead(Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), headSize);
	VHAL_CHECK_EQ(writer.GetFreeSize(), 0U);

	buffer.insert(buffer.end(), packet.payload.begin(), packet.payload.end());
	VHAL_CHECK(buffer == whole);
}


// Builds a PUBLISH with the given fields. The packet identifier is set only when the quality is above AtMostOnce, as Decode sets it.
static PublishPacket MakePublish(std::string_view topic, std::span<const uint8> payload, QualityOfService quality, bool retain, bool duplicate, uint16 identifier) {
	PublishPacket packet;
	packet.topic = topic;
	packet.payload = payload;
	packet.quality = quality;
	packet.retain = retain;
	packet.duplicate = duplicate;
	if (quality != QualityOfService::AtMostOnce) {
		packet.packetIdentifier = identifier;
	}

	return packet;
}


// Decodes a PUBLISH response body with the given type and flags, and checks the status.
static void ExpectResponseDecodeStatus(PacketType type, uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<PublishResponsePacket> result = PublishResponsePacket::Decode(Version311, type, flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Encodes a PUBLISH response into a buffer of exactly four bytes, and checks the bytes against the expected ones.
static void ExpectResponseBytes(PacketType type, uint16 identifier, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	PublishResponsePacket packet{ type, identifier };
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// ---------------------------------------------------------------------------------------------------------------------
// Byte-exact encodings (MQTT 3.1.1 sections 3.3.1 to 3.3.2)

// QoS 0, no RETAIN, no DUP: the flags are 0000, so the first byte is 0x30. The variable header is the topic "a" (0x00 0x01 'a'), and
// the payload is 0x01 0x02. The Remaining Length is 3 + 2 = 5.
static void EncodesQosZeroByteForByte() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::AtMostOnce, false, false, 0U);
	ExpectPublishBytes(packet, { 0x30U, 0x05U, 0x00U, 0x01U, 'a', 0x01U, 0x02U });
}


// QoS 0 with RETAIN: the flags are 0001, so the first byte is 0x31, and the rest is the same as above.
static void EncodesQosZeroWithRetainByteForByte() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::AtMostOnce, true, false, 0U);
	ExpectPublishBytes(packet, { 0x31U, 0x05U, 0x00U, 0x01U, 'a', 0x01U, 0x02U });
}


// QoS 0 ignores the packet identifier: no two bytes of identifier are written, so the bytes are the same as with identifier 0.
static void EncodesQosZeroIgnoringThePacketIdentifier() {
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(), QualityOfService::AtMostOnce, false, false, 0x1234U);
	packet.packetIdentifier = 0x1234U;
	ExpectPublishBytes(packet, { 0x30U, 0x03U, 0x00U, 0x01U, 'a' });
}


// QoS 1 with DUP and RETAIN: the flags are DUP (bit 3) + QoS 1 (bit 1) + RETAIN (bit 0) = 1011, so the first byte is 0x3B. The
// variable header is the topic "a" and the Packet Identifier 0x1234, and the payload is 0x01 0x02. The Remaining Length is 7.
static void EncodesQosOneWithDuplicateAndRetainByteForByte() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::AtLeastOnce, true, true, 0x1234U);
	ExpectPublishBytes(packet, { 0x3BU, 0x07U, 0x00U, 0x01U, 'a', 0x12U, 0x34U, 0x01U, 0x02U });
}


// QoS 1 with DUP and no RETAIN: the flags are 1010, so the first byte is 0x3A.
static void EncodesQosOneWithDuplicateByteForByte() {
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(), QualityOfService::AtLeastOnce, false, true, 0x0005U);
	ExpectPublishBytes(packet, { 0x3AU, 0x05U, 0x00U, 0x01U, 'a', 0x00U, 0x05U });
}


// QoS 1 with no DUP and no RETAIN: the flags are 0010, so the first byte is 0x32.
static void EncodesQosOneByteForByte() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::AtLeastOnce, false, false, 0x0001U);
	ExpectPublishBytes(packet, { 0x32U, 0x07U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, 0x01U, 0x02U });
}


// QoS 2 with no DUP and no RETAIN: the flags are 0100, so the first byte is 0x34. The Packet Identifier is 0x0001.
static void EncodesQosTwoByteForByte() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::ExactlyOnce, false, false, 0x0001U);
	ExpectPublishBytes(packet, { 0x34U, 0x07U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, 0x01U, 0x02U });
}


// QoS 2 with RETAIN and no DUP: the flags are 0101, so the first byte is 0x35.
static void EncodesQosTwoWithRetainByteForByte() {
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(), QualityOfService::ExactlyOnce, true, false, 0xFFFFU);
	ExpectPublishBytes(packet, { 0x35U, 0x05U, 0x00U, 0x01U, 'a', 0xFFU, 0xFFU });
}


// An empty payload at QoS 0: the Remaining Length is the topic only, 3.
static void EncodesAnEmptyPayloadByteForByte() {
	PublishPacket packet = MakePublish("t", std::span<const uint8>(), QualityOfService::AtMostOnce, false, false, 0U);
	ExpectPublishBytes(packet, { 0x30U, 0x03U, 0x00U, 0x01U, 't' });
}


// The Remaining Length crosses the Variable Byte Integer boundaries: 127 and 128, 16383 and 16384. Each case is the fixed header and
// the topic "a" (0x00 0x01 'a'), then a payload of the length that gives the Remaining Length, with the lengths written out by hand.
static void EncodesTheRemainingLengthAcrossTheVariableByteBoundaries() {
	struct LengthCase {
		std::size_t payloadSize;
		std::vector<uint8> headerBytes;
	};

	const std::vector<LengthCase> cases = {
		{ 124U, { 0x30U, 0x7FU } },
		{ 125U, { 0x30U, 0x80U, 0x01U } },
		{ 16380U, { 0x30U, 0xFFU, 0x7FU } },
		{ 16381U, { 0x30U, 0x80U, 0x80U, 0x01U } }
	};

	for (const LengthCase& lengthCase : cases) {
		std::vector<uint8> payload(lengthCase.payloadSize, 0x5AU);
		PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(payload), QualityOfService::AtMostOnce, false, false, 0U);

		std::vector<uint8> expected = lengthCase.headerBytes;
		expected.insert(expected.end(), { 0x00U, 0x01U, 'a' });
		expected.insert(expected.end(), payload.begin(), payload.end());
		ExpectPublishBytes(packet, expected);
	}
}


// The example bytes decode to the packets that they were written from.
static void DecodesTheExampleBytes() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	const std::vector<uint8> qosZero = { 0x30U, 0x05U, 0x00U, 0x01U, 'a', 0x01U, 0x02U };
	Result<PublishPacket> decodedZero = DecodeWholePublish(std::span<const uint8>(qosZero));
	VHAL_CHECK(decodedZero.IsOk());
	if (decodedZero.IsOk()) {
		ExpectSamePublish(MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::AtMostOnce, false, false, 0U), decodedZero.Value());
	}

	const std::vector<uint8> qosOne = { 0x3BU, 0x07U, 0x00U, 0x01U, 'a', 0x12U, 0x34U, 0x01U, 0x02U };
	Result<PublishPacket> decodedOne = DecodeWholePublish(std::span<const uint8>(qosOne));
	VHAL_CHECK(decodedOne.IsOk());
	if (decodedOne.IsOk()) {
		ExpectSamePublish(MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::AtLeastOnce, true, true, 0x1234U), decodedOne.Value());
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// EncodeHead and the payload

// EncodeHead followed by the payload bytes gives exactly the bytes of Encode, for each QoS, with and without RETAIN and DUP, and with an
// empty payload.
static void EncodeHeadThenPayloadGivesTheBytesOfEncode() {
	static constexpr std::array<uint8, 3> Payload = { 0xA0U, 0xA1U, 0xA2U };
	for (uint8 qosValue = 0U; qosValue <= 2U; qosValue++) {
		for (bool retain : { false, true }) {
			for (bool duplicate : { false, true }) {
				if (qosValue == 0U && duplicate) {
					continue;
				}

				QualityOfService quality = static_cast<QualityOfService>(qosValue);
				ExpectHeadThenPayloadMatchesEncode(MakePublish(TopicText, std::span<const uint8>(Payload), quality, retain, duplicate, 0x0102U));
				ExpectHeadThenPayloadMatchesEncode(MakePublish("sport/tennis", std::span<const uint8>(), quality, retain, duplicate, 0x0102U));
			}
		}
	}
}


// EncodeHead refuses a head that does not fit, with bufferOverflow, and writes nothing. The same holds for Encode one byte short.
static void EncodeHeadAndEncodeWriteNothingWhenOneByteTooSmall() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::AtLeastOnce, false, false, 0x0001U);

	// The head is 2 (fixed header) + 3 (topic) + 2 (identifier) = 7 bytes, and the whole packet is 9 bytes.
	std::vector<uint8> headBuffer(6U, Sentinel);
	Writer headWriter{ std::span<uint8>(headBuffer) };
	VHAL_CHECK_EQ(packet.EncodeHead(Version311, headWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(headWriter.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(headBuffer, Sentinel));

	std::vector<uint8> packetBuffer(8U, Sentinel);
	Writer packetWriter{ std::span<uint8>(packetBuffer) };
	VHAL_CHECK_EQ(packet.Encode(Version311, packetWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(packetWriter.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(packetBuffer, Sentinel));
}


// ---------------------------------------------------------------------------------------------------------------------
// Round trips

// Every QoS, RETAIN and DUP combination, with an empty payload and a non-empty one, round trips. At QoS 0 the identifier is 0, because
// Decode does not read one.
static void RoundTripsEveryCombinationOfQosRetainAndDuplicate() {
	static constexpr std::array<uint8, 3> Payload = { 0x10U, 0x20U, 0x30U };
	static constexpr std::array<std::string_view, 3> Topics = { "a", "sport/tennis/player1", "/" };
	for (uint8 qosValue = 0U; qosValue <= 2U; qosValue++) {
		QualityOfService quality = static_cast<QualityOfService>(qosValue);
		for (bool retain : { false, true }) {
			for (bool duplicate : { false, true }) {
				if (qosValue == 0U && duplicate) {
					continue;
				}

				for (std::string_view topic : Topics) {
					uint16 identifier = (qosValue == 0U) ? static_cast<uint16>(0U) : static_cast<uint16>(0xBEEFU);
					ExpectPublishRoundTrip(MakePublish(topic, std::span<const uint8>(), quality, retain, duplicate, identifier));
					ExpectPublishRoundTrip(MakePublish(topic, std::span<const uint8>(Payload), quality, retain, duplicate, identifier));
				}
			}
		}
	}
}


// The Packet Identifier edges round trip: the smallest and the largest value at QoS 1 and 2.
static void RoundTripsTheIdentifierEdges() {
	for (uint16 identifier : { static_cast<uint16>(1U), static_cast<uint16>(0x00FFU), static_cast<uint16>(0xFFFFU) }) {
		ExpectPublishRoundTrip(MakePublish(TopicText, std::span<const uint8>(), QualityOfService::AtLeastOnce, false, false, identifier));
		ExpectPublishRoundTrip(MakePublish(TopicText, std::span<const uint8>(), QualityOfService::ExactlyOnce, false, false, identifier));
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Decode: each MUST rule of MQTT 3.1.1 section 3.3 and 2.3.1, with its own failing case.

// MQTT 3.3.1.2, MQTT-3.3.1-4: both QoS bits set to 1 (QoS 3) is not allowed, and the receiver closes the connection.
static void DecodeRefusesQosThree() {
	const std::vector<uint8> body = { 0x00U, 0x01U, 'a', 0x00U, 0x01U };
	ExpectPublishDecodeStatus(0x06U, body, ResultStatus::protocolError);
	ExpectPublishDecodeStatus(0x07U, body, ResultStatus::protocolError);
}


// MQTT 3.3.1.1, MQTT-3.3.1-2: the DUP flag is 0 for every QoS 0 message. DUP with RETAIN and QoS 0 is refused the same way.
static void DecodeRefusesDuplicateWithQosZero() {
	const std::vector<uint8> body = { 0x00U, 0x01U, 'a' };
	ExpectPublishDecodeStatus(0x08U, body, ResultStatus::protocolError);
	ExpectPublishDecodeStatus(0x09U, body, ResultStatus::protocolError);
}


// MQTT 3.3.2.1, MQTT-3.3.2-2: the Topic Name has no wildcard. "+" and "#" in any place are refused.
static void DecodeRefusesAWildcardTopic() {
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x03U, 'a', '/', '+' }, ResultStatus::protocolError);
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, '#' }, ResultStatus::protocolError);
	ExpectPublishDecodeStatus(0x02U, { 0x00U, 0x03U, 'a', '#', 'b', 0x00U, 0x01U }, ResultStatus::protocolError);
}


// MQTT 4.7.3-1: a Topic Name is at least one character long, so the empty topic is refused.
static void DecodeRefusesAnEmptyTopic() {
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x00U }, ResultStatus::protocolError);
}


// MQTT 3.3.2.1 and 1.5.3: the topic is a well-formed UTF-8 string. A truncated sequence is malformed, so invalidData.
static void DecodeRefusesATopicThatIsNotUtf8() {
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x02U, 'a', 0xC3U }, ResultStatus::invalidData);
}


// MQTT 1.5.3, MQTT-1.5.3-2: the topic must not contain U+0000, so a NUL byte is malformed.
static void DecodeRefusesATopicWithANullCharacter() {
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x03U, 'a', 0x00U, 'b' }, ResultStatus::invalidData);
}


// MQTT 2.3.1, MQTT-2.3.1-1: a PUBLISH with QoS 1 or 2 carries a non-zero Packet Identifier.
static void DecodeRefusesPacketIdentifierZero() {
	const std::vector<uint8> body = { 0x00U, 0x01U, 'a', 0x00U, 0x00U, 0x01U };
	ExpectPublishDecodeStatus(0x02U, body, ResultStatus::protocolError);
	ExpectPublishDecodeStatus(0x04U, body, ResultStatus::protocolError);
}


// The flags are the low nibble of the fixed header. A value with a bit above the nibble is refused with invalidData.
static void DecodeRefusesFlagsAboveTheNibble() {
	ExpectPublishDecodeStatus(0x10U, { 0x00U, 0x01U, 'a' }, ResultStatus::invalidData);
}


// A QoS 0 body cut at every length: the topic must be whole, so the bodies that end inside the topic (or before its length) are
// invalidData. The body is complete from the end of the topic on, because the payload is the rest of the body.
static void DecodeRefusesAQosZeroBodyThatEndsInsideTheTopic() {
	const std::vector<uint8> body = { 0x00U, 0x02U, 'a', 'b', 0x01U };
	for (std::size_t length = 0; length < body.size(); length++) {
		std::vector<uint8> cut(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(length));
		ResultStatus expected = (length < 4U) ? ResultStatus::invalidData : ResultStatus::ok;
		ExpectPublishDecodeStatus(0x00U, cut, expected);
	}

	ExpectPublishDecodeStatus(0x00U, body, ResultStatus::ok);
}


// A QoS 1 and QoS 2 body cut at every length: the topic and the Packet Identifier must be whole, so every body shorter than 6 bytes is
// invalidData. The payload after them is empty, which is still a valid packet.
static void DecodeRefusesAQosOneOrTwoBodyThatIsShort() {
	const std::vector<uint8> body = { 0x00U, 0x02U, 'a', 'b', 0x00U, 0x07U, 0x01U };
	for (uint8 flags : { static_cast<uint8>(0x02U), static_cast<uint8>(0x04U) }) {
		for (std::size_t length = 0; length < body.size(); length++) {
			std::vector<uint8> cut(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(length));
			ResultStatus expected = (length < 6U) ? ResultStatus::invalidData : ResultStatus::ok;
			ExpectPublishDecodeStatus(flags, cut, expected);
		}
	}

	ExpectPublishDecodeStatus(0x02U, body, ResultStatus::ok);
}


// An empty body has no topic, so it is invalidData.
static void DecodeRefusesAnEmptyBody() {
	ExpectPublishDecodeStatus(0x00U, {}, ResultStatus::invalidData);
}


// ---------------------------------------------------------------------------------------------------------------------
// Encode: the same rules, refused before anything is written.

static void EncodeRefusesQosThreeWithoutWriting() {
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(), static_cast<QualityOfService>(3U), false, false, 0x0001U);
	ExpectEncodeRefusesWithoutWriting(packet, ResultStatus::invalidData);
}


// MQTT 3.3.1.1, MQTT-3.3.1-2: DUP with QoS 0 is refused by Encode too.
static void EncodeRefusesDuplicateWithQosZeroWithoutWriting() {
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(), QualityOfService::AtMostOnce, false, true, 0U);
	ExpectEncodeRefusesWithoutWriting(packet, ResultStatus::invalidData);
}


// MQTT 3.3.2.1, MQTT-3.3.2-2 and MQTT-4.7.3-1: the Topic Name has no wildcard and is at least one character long. A topic that is not
// well-formed UTF-8, one with U+0000, and one of 65536 bytes (above MaxStringBytes) are refused too.
static void EncodeRefusesAnInvalidTopicWithoutWriting() {
	const std::string longTopic(65536U, 'x');
	const std::array<std::string_view, 6> topics = { "", "a/+", "a/#", "#", std::string_view("a\xC3", 2U), std::string_view("a\0b", 3U) };
	for (std::string_view topic : topics) {
		PublishPacket packet = MakePublish(topic, std::span<const uint8>(), QualityOfService::AtMostOnce, false, false, 0U);
		ExpectEncodeRefusesWithoutWriting(packet, ResultStatus::invalidData);
	}

	PublishPacket longPacket = MakePublish(longTopic, std::span<const uint8>(), QualityOfService::AtMostOnce, false, false, 0U);
	ExpectEncodeRefusesWithoutWriting(longPacket, ResultStatus::invalidData);
}


// MQTT 2.3.1, MQTT-2.3.1-1: a PUBLISH with QoS 1 or 2 must have a non-zero identifier.
static void EncodeRefusesPacketIdentifierZeroWithoutWriting() {
	ExpectEncodeRefusesWithoutWriting(MakePublish(TopicText, std::span<const uint8>(), QualityOfService::AtLeastOnce, false, false, 0U), ResultStatus::invalidData);
	ExpectEncodeRefusesWithoutWriting(MakePublish(TopicText, std::span<const uint8>(), QualityOfService::ExactlyOnce, false, false, 0U), ResultStatus::invalidData);
}


// The Remaining Length is the variable header plus the payload. The largest value is MaxVariableByteInteger. The payload is only sized
// here: GetRemainingLength reads no payload byte, and Encode refuses before it reads one.
static void RemainingLengthRefusesAPayloadAboveTheLimit() {
	std::span<const uint8> fullPayload(&HugePayloadByte, static_cast<std::size_t>(MaxVariableByteInteger) - 3U);
	PublishPacket fits = MakePublish(TopicText, fullPayload, QualityOfService::AtMostOnce, false, false, 0U);
	Result<uint32> remainingLength = fits.GetRemainingLength(Version311);
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsOk()) {
		VHAL_CHECK_EQ(remainingLength.Value(), MaxVariableByteInteger);
	}

	std::span<const uint8> oneMore(&HugePayloadByte, static_cast<std::size_t>(MaxVariableByteInteger) - 2U);
	PublishPacket tooLarge = MakePublish(TopicText, oneMore, QualityOfService::AtMostOnce, false, false, 0U);
	VHAL_CHECK_EQ(StatusOf(tooLarge.GetRemainingLength(Version311)), ResultStatus::outOfRange);

	std::vector<uint8> buffer(64U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(tooLarge.Encode(Version311, writer), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
}


// A packet one byte too big for its buffer is refused with bufferOverflow, and nothing is written.
static void EncodeWritesNothingWhenThePacketDoesNotFit() {
	static constexpr std::array<uint8, 2> Payload = { 0x01U, 0x02U };
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(Payload), QualityOfService::ExactlyOnce, false, false, 0x0001U);
	std::vector<uint8> whole = EncodeToVector(packet);

	std::vector<uint8> buffer(whole.size() - 1U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


// Version5 is refused with notSupported by every method.
static void PublishRefusesVersion5() {
	PublishPacket packet = MakePublish(TopicText, std::span<const uint8>(), QualityOfService::AtLeastOnce, false, false, 0x0001U);
	VHAL_CHECK_EQ(StatusOf(packet.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);

	std::vector<uint8> buffer(64U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(packet.EncodeHead(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);

	const std::vector<uint8> body = { 0x00U, 0x01U, 'a', 0x00U, 0x01U };
	Result<PublishPacket> decoded = PublishPacket::Decode(ProtocolVersion::Version5, 0x02U, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::notSupported);
}


// ---------------------------------------------------------------------------------------------------------------------
// PUBACK, PUBREC, PUBREL and PUBCOMP (MQTT 3.1.1 sections 3.4 to 3.7)

// Each response is the fixed header, then the Packet Identifier 0x1234. The first bytes are the types 4, 5, 6 and 7 with flags 0000
// for PUBACK, PUBREC and PUBCOMP, and 0010 for PUBREL: 0x40, 0x50, 0x62 and 0x70. The Remaining Length is 2.
static void EncodesEachResponseByteForByte() {
	ExpectResponseBytes(PacketType::PublishAcknowledge, 0x1234U, { 0x40U, 0x02U, 0x12U, 0x34U });
	ExpectResponseBytes(PacketType::PublishReceived, 0x1234U, { 0x50U, 0x02U, 0x12U, 0x34U });
	ExpectResponseBytes(PacketType::PublishRelease, 0x1234U, { 0x62U, 0x02U, 0x12U, 0x34U });
	ExpectResponseBytes(PacketType::PublishComplete, 0x1234U, { 0x70U, 0x02U, 0x12U, 0x34U });
}


// Each response type round trips, with the smallest, a middle and the largest identifier.
static void RoundTripsEveryResponseType() {
	const std::array<PacketType, 4> types = { PacketType::PublishAcknowledge, PacketType::PublishReceived, PacketType::PublishRelease, PacketType::PublishComplete };
	for (PacketType type : types) {
		for (uint16 identifier : { static_cast<uint16>(1U), static_cast<uint16>(0x00FFU), static_cast<uint16>(0xFFFFU) }) {
			PublishResponsePacket packet{ type, identifier };
			std::vector<uint8> buffer(4U, Sentinel);
			Writer writer{ std::span<uint8>(buffer) };
			VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::ok);
			VHAL_CHECK_EQ(writer.GetSize(), 4U);

			uint8 flags = static_cast<uint8>(buffer[0] & 0x0FU);
			Result<PublishResponsePacket> decoded = PublishResponsePacket::Decode(Version311, type, flags, std::span<const uint8>(buffer).subspan(2U));
			VHAL_CHECK(decoded.IsOk());
			if (decoded.IsOk()) {
				VHAL_CHECK(decoded.Value().type == type);
				VHAL_CHECK_EQ(decoded.Value().packetIdentifier, identifier);
			}
		}
	}
}


// The Remaining Length of every response is 2.
static void ResponseRemainingLengthIsTwo() {
	const std::array<PacketType, 4> types = { PacketType::PublishAcknowledge, PacketType::PublishReceived, PacketType::PublishRelease, PacketType::PublishComplete };
	for (PacketType type : types) {
		Result<uint32> remainingLength = PublishResponsePacket{ type, 1U }.GetRemainingLength(Version311);
		VHAL_CHECK(remainingLength.IsOk());
		if (remainingLength.IsOk()) {
			VHAL_CHECK_EQ(remainingLength.Value(), 2U);
		}
	}
}


// The type must be one of the four. A PUBLISH, a SUBSCRIBE and a PINGREQ are refused with invalidData.
static void ResponseDecodeRefusesAWrongType() {
	const std::vector<uint8> body = { 0x00U, 0x01U };
	const std::array<PacketType, 4> wrongTypes = { PacketType::Publish, PacketType::Subscribe, PacketType::PingRequest, PacketType::Connect };
	for (PacketType type : wrongTypes) {
		Result<PublishResponsePacket> decoded = PublishResponsePacket::Decode(Version311, type, 0U, std::span<const uint8>(body));
		VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::invalidData);
	}
}


// MQTT 3.1.1 section 2.2.2, MQTT-3.6.1-1: PUBREL takes flags 0010, and the other three take 0000. Any other flags are protocolError.
static void ResponseDecodeRefusesWrongFlags() {
	const std::vector<uint8> body = { 0x00U, 0x01U };
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0x01U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0x02U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishReceived, 0x02U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishComplete, 0x02U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x00U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x03U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x0FU, body, ResultStatus::protocolError);
}


// The body is exactly two bytes. Shorter and longer bodies are invalidData.
static void ResponseDecodeRefusesAWrongLength() {
	const std::array<PacketType, 4> types = { PacketType::PublishAcknowledge, PacketType::PublishReceived, PacketType::PublishRelease, PacketType::PublishComplete };
	const std::array<std::vector<uint8>, 3> bodies = { std::vector<uint8>{}, std::vector<uint8>{ 0x00U }, std::vector<uint8>{ 0x00U, 0x01U, 0x02U } };
	for (PacketType type : types) {
		uint8 flags = (type == PacketType::PublishRelease) ? static_cast<uint8>(0x02U) : static_cast<uint8>(0x00U);
		for (const std::vector<uint8>& body : bodies) {
			ExpectResponseDecodeStatus(type, flags, body, ResultStatus::invalidData);
		}
	}
}


// MQTT 2.3.1, MQTT-2.3.1-1: a Packet Identifier of 0 is protocolError in Decode.
static void ResponseDecodeRefusesIdentifierZero() {
	const std::vector<uint8> body = { 0x00U, 0x00U };
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0x00U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishReceived, 0x00U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x02U, body, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishComplete, 0x00U, body, ResultStatus::protocolError);
}


// Encode refuses another type and a Packet Identifier of 0, with invalidData, and writes nothing.
static void ResponseEncodeRefusesInvalidFieldsWithoutWriting() {
	const std::array<PacketType, 3> wrongTypes = { PacketType::Publish, PacketType::Subscribe, PacketType::PingResponse };
	for (PacketType type : wrongTypes) {
		std::vector<uint8> buffer(8U, Sentinel);
		Writer writer{ std::span<uint8>(buffer) };
		PublishResponsePacket packet{ type, 1U };
		VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::invalidData);
		VHAL_CHECK_EQ(writer.GetSize(), 0U);
		VHAL_CHECK(IsFilledWith(buffer, Sentinel));
	}

	std::vector<uint8> buffer(8U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	PublishResponsePacket zeroIdentifier{ PacketType::PublishRelease, 0U };
	VHAL_CHECK_EQ(zeroIdentifier.Encode(Version311, writer), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


// A response that does not fit in its buffer is refused with bufferOverflow and writes nothing.
static void ResponseEncodeWritesNothingWhenItDoesNotFit() {
	std::vector<uint8> buffer(3U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	PublishResponsePacket packet{ PacketType::PublishComplete, 0x1234U };
	VHAL_CHECK_EQ(packet.Encode(Version311, writer), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


// Version5 is refused with notSupported by every response method.
static void ResponseRefusesVersion5() {
	PublishResponsePacket packet{ PacketType::PublishAcknowledge, 1U };
	VHAL_CHECK_EQ(StatusOf(packet.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);

	std::vector<uint8> buffer(4U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);

	const std::vector<uint8> body = { 0x00U, 0x01U };
	Result<PublishResponsePacket> decoded = PublishResponsePacket::Decode(ProtocolVersion::Version5, PacketType::PublishAcknowledge, 0U, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::notSupported);
}


int main() {
	EncodesQosZeroByteForByte();
	EncodesQosZeroWithRetainByteForByte();
	EncodesQosZeroIgnoringThePacketIdentifier();
	EncodesQosOneWithDuplicateAndRetainByteForByte();
	EncodesQosOneWithDuplicateByteForByte();
	EncodesQosOneByteForByte();
	EncodesQosTwoByteForByte();
	EncodesQosTwoWithRetainByteForByte();
	EncodesAnEmptyPayloadByteForByte();
	EncodesTheRemainingLengthAcrossTheVariableByteBoundaries();
	DecodesTheExampleBytes();
	EncodeHeadThenPayloadGivesTheBytesOfEncode();
	EncodeHeadAndEncodeWriteNothingWhenOneByteTooSmall();
	RoundTripsEveryCombinationOfQosRetainAndDuplicate();
	RoundTripsTheIdentifierEdges();
	DecodeRefusesQosThree();
	DecodeRefusesDuplicateWithQosZero();
	DecodeRefusesAWildcardTopic();
	DecodeRefusesAnEmptyTopic();
	DecodeRefusesATopicThatIsNotUtf8();
	DecodeRefusesATopicWithANullCharacter();
	DecodeRefusesPacketIdentifierZero();
	DecodeRefusesFlagsAboveTheNibble();
	DecodeRefusesAQosZeroBodyThatEndsInsideTheTopic();
	DecodeRefusesAQosOneOrTwoBodyThatIsShort();
	DecodeRefusesAnEmptyBody();
	EncodeRefusesQosThreeWithoutWriting();
	EncodeRefusesDuplicateWithQosZeroWithoutWriting();
	EncodeRefusesAnInvalidTopicWithoutWriting();
	EncodeRefusesPacketIdentifierZeroWithoutWriting();
	RemainingLengthRefusesAPayloadAboveTheLimit();
	EncodeWritesNothingWhenThePacketDoesNotFit();
	PublishRefusesVersion5();
	EncodesEachResponseByteForByte();
	RoundTripsEveryResponseType();
	ResponseRemainingLengthIsTwo();
	ResponseDecodeRefusesAWrongType();
	ResponseDecodeRefusesWrongFlags();
	ResponseDecodeRefusesAWrongLength();
	ResponseDecodeRefusesIdentifierZero();
	ResponseEncodeRefusesInvalidFieldsWithoutWriting();
	ResponseEncodeWritesNothingWhenItDoesNotFit();
	ResponseRefusesVersion5();
	return VhalCheck::Finish("TestPublishPacket");
}
