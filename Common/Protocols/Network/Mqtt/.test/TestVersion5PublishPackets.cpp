// The MQTT 5.0 PUBLISH packet and its four acknowledgements (Version5/PublishPackets.h): a PUBLISH with every field set, byte for byte and back,
// EncodeHead followed by the payload, the empty topic with a Topic Alias, the rules of PUBLISH with the status of each, the body cut at every length
// that the variable header takes, the Subscription Identifiers that repeat, the acknowledgements in their short and full forms, the reason codes
// that each one may carry, the flags of PUBREL, and the refusals of Encode, which write nothing. The expected bytes are written out by hand from the
// layouts of MQTT 5.0 sections 3.3 to 3.7, with each Remaining Length and Property Length summed by hand, and are not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Version5/PublishPackets.h>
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


using Mqtt::PacketType;
using Mqtt::QualityOfService;
using Mqtt::Writer;
using Mqtt::Version5::PropertyCursor;
using Mqtt::Version5::PropertyEntry;
using Mqtt::Version5::PublishPacket;
using Mqtt::Version5::PublishResponsePacket;
using Mqtt::Version5::ReasonCode;
using Mqtt::Version5::StringPair;
using Mqtt::Version5::SubscriptionIdentifierList;
using Mqtt::Version5::UserPropertyView;


static constexpr uint8 Sentinel = 0xEEU;

// The payload of the full PUBLISH. It has static storage, so the view in the packet stays valid.
static constexpr std::array<uint8, 2> PayloadBytes = { 'h', 'i' };

// The Correlation Data of the full PUBLISH.
static constexpr std::array<uint8, 2> CorrelationBytes = { 0x0DU, 0x0AU };

// The User Property "k" = "v" of the packets, as its bytes (identifier 0x26, then the two strings).
static constexpr std::array<uint8, 7> UserPropertyBytes = { 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' };

// The one-byte payload of the QoS 2 PUBLISH.
static constexpr std::array<uint8, 1> SingleByteBytes = { 'x' };


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// Encodes a packet into a buffer of exactly the expected size, and checks the bytes and the size.
template<typename Packet>
static void ExpectEncodedBytes(const Packet& packet, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// Encodes a packet into a 256-byte buffer, and checks that the refusal is the status given, that nothing was written, and that the buffer is as it was.
template<typename Packet>
static void ExpectEncodeRefused(const Packet& packet, ResultStatus expected) {
	std::vector<uint8> buffer(256U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(writer), expected);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(buffer == std::vector<uint8>(256U, Sentinel));
}


// Decodes a PUBLISH body with the given flags, and checks the status.
static void ExpectPublishDecodeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<PublishPacket> result = PublishPacket::Decode(flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// Decodes an acknowledgement body with the given type and flags, and checks the status.
static void ExpectResponseDecodeStatus(PacketType packetType, uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	Result<PublishResponsePacket> result = PublishResponsePacket::Decode(packetType, flags, std::span<const uint8>(body));
	VHAL_CHECK_EQ(StatusOf(result), expected);
}


// The full PUBLISH of QoS 1 with RETAIN set, with every field: 51 bytes. Remaining Length 49 is the variable header of 47 (the topic, the Packet
// Identifier and the properties of 39 bytes, with its Property Length byte) and the 2-byte payload. Section 3.3.2.3 gives the properties in this order.
static std::vector<uint8> FullPublishBytes() {
	return {
		// Fixed header: PUBLISH, DUP 0, QoS 1 (0011 in the flags), RETAIN 1 (section 3.3.1), Remaining Length 49
		0x33U, 0x31U,
		// Topic Name "a/b" (section 3.3.2.1)
		0x00U, 0x03U, 'a', '/', 'b',
		// Packet Identifier 7 (section 3.3.2.2)
		0x00U, 0x07U,
		// Property Length 39 (section 3.3.2.3)
		0x27U,
		0x01U, 0x01U,                                  // Payload Format Indicator 1 (section 3.3.2.3.2)
		0x02U, 0x00U, 0x00U, 0x01U, 0x2CU,            // Message Expiry Interval 300 (section 3.3.2.3.3)
		0x23U, 0x00U, 0x05U,                           // Topic Alias 5 (section 3.3.2.3.4)
		0x08U, 0x00U, 0x03U, 'r', '/', 't',            // Response Topic "r/t" (section 3.3.2.3.5)
		0x09U, 0x00U, 0x02U, 0x0DU, 0x0AU,            // Correlation Data (section 3.3.2.3.6)
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v',  // User Property "k" = "v" (section 3.3.2.3.7)
		0x0BU, 0x07U,                                  // Subscription Identifier 7 (section 3.3.2.3.8)
		0x0BU, 0xFFU, 0xFFU, 0xFFU, 0x7FU,            // Subscription Identifier 268,435,455, the largest, in four bytes
		0x03U, 0x00U, 0x01U, 't',                      // Content Type "t" (section 3.3.2.3.9)
		// Payload "hi" (section 3.3.3)
		'h', 'i'
	};
}


// The full PUBLISH with every field set, as the test's own values.
static PublishPacket FullPublish() {
	static constexpr std::array<uint32, 2> SubscriptionIdentifiers = { 7U, 268435455U };
	PublishPacket packet;
	packet.quality = QualityOfService::AtLeastOnce;
	packet.retain = true;
	packet.topic = "a/b";
	packet.packetIdentifier = 7U;
	packet.payloadFormatIndicator = true;
	packet.messageExpiryInterval = 300U;
	packet.topicAlias = 5U;
	packet.responseTopic = "r/t";
	packet.correlationData = std::span<const uint8>(CorrelationBytes);
	packet.contentType = "t";
	packet.subscriptionIdentifiers = SubscriptionIdentifierList(std::span<const uint32>(SubscriptionIdentifiers));
	packet.userProperties = UserPropertyView(std::span<const uint8>(UserPropertyBytes));
	packet.payload = PayloadBytes;
	return packet;
}


// Encodes the full PUBLISH of QoS 1 and checks the bytes.
static void EncodesTheFullPublishByteForByte() {
	PublishPacket packet = FullPublish();
	ExpectEncodedBytes(packet, FullPublishBytes());
}


// Decodes the body of the full PUBLISH and gives back each field, and the payload and the Subscription Identifiers as views.
static void DecodesTheFullPublishWithEveryField() {
	std::vector<uint8> bytes = FullPublishBytes();
	std::span<const uint8> body = std::span<const uint8>(bytes).subspan(2U);
	Result<PublishPacket> result = PublishPacket::Decode(0x03U, body);
	VHAL_CHECK(result.IsOk());
	if (result.IsErr()) {
		return;
	}

	const PublishPacket& decoded = result.Value();
	VHAL_CHECK_EQ(decoded.duplicate, false);
	VHAL_CHECK_EQ(decoded.quality, QualityOfService::AtLeastOnce);
	VHAL_CHECK_EQ(decoded.retain, true);
	VHAL_CHECK_EQ(decoded.topic, std::string_view("a/b"));
	VHAL_CHECK_EQ(decoded.packetIdentifier, 7U);
	VHAL_CHECK(decoded.topicAlias.has_value());
	VHAL_CHECK_EQ(decoded.topicAlias.value_or(0U), 5U);
	VHAL_CHECK(decoded.payloadFormatIndicator.has_value());
	VHAL_CHECK_EQ(decoded.payloadFormatIndicator.value_or(false), true);
	VHAL_CHECK_EQ(decoded.messageExpiryInterval.value_or(0U), 300U);
	VHAL_CHECK_EQ(decoded.responseTopic.value_or(std::string_view()), std::string_view("r/t"));
	VHAL_CHECK(decoded.correlationData.has_value());
	VHAL_CHECK(decoded.correlationData.value().size() == CorrelationBytes.size());
	VHAL_CHECK_EQ(decoded.contentType.value_or(std::string_view()), std::string_view("t"));

	std::vector<uint32> identifiers;
	for (uint32 identifier : decoded.subscriptionIdentifiers) {
		identifiers.push_back(identifier);
	}

	VHAL_CHECK(identifiers == (std::vector<uint32>{ 7U, 268435455U }));

	PropertyCursor userCursor = decoded.userProperties.GetCursor();
	PropertyEntry userEntry;
	VHAL_CHECK(userCursor.Next(userEntry));
	Result<StringPair> userPair = userEntry.AsStringPair();
	VHAL_CHECK(userPair.IsOk());
	if (userPair.IsOk()) {
		VHAL_CHECK_EQ(userPair.Value().name, std::string_view("k"));
		VHAL_CHECK_EQ(userPair.Value().value, std::string_view("v"));
	}

	VHAL_CHECK(!userCursor.Next(userEntry));
	VHAL_CHECK_EQ(decoded.payload.size(), PayloadBytes.size());
	VHAL_CHECK(std::vector<uint8>(decoded.payload.begin(), decoded.payload.end()) == std::vector<uint8>(PayloadBytes.begin(), PayloadBytes.end()));
}


// Encodes a minimal QoS 0 PUBLISH: the topic "a", no Packet Identifier, no properties and an empty payload. Remaining Length is 4.
static void EncodesTheMinimalPublishByteForByte() {
	PublishPacket packet;
	packet.topic = "a";
	ExpectEncodedBytes(packet, { 0x30U, 0x04U, 0x00U, 0x01U, 'a', 0x00U });
}


// The EncodeHead of the full PUBLISH writes the 49 bytes before the payload, and the payload is written after them to give the bytes of Encode.
static void EncodeHeadWritesEverythingButThePayload() {
	PublishPacket packet = FullPublish();
	std::vector<uint8> expected = FullPublishBytes();
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.EncodeHead(writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size() - PayloadBytes.size());
	VHAL_CHECK(std::vector<uint8>(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(writer.GetSize())) ==
		std::vector<uint8>(expected.begin(), expected.end() - static_cast<std::ptrdiff_t>(PayloadBytes.size())));

	// The head writes nothing when it does not fit, and the bytes of the payload then follow as the caller sends them.
	std::vector<uint8> small(expected.size() - PayloadBytes.size() - 1U, Sentinel);
	Writer smallWriter{ std::span<uint8>(small) };
	VHAL_CHECK_EQ(packet.EncodeHead(smallWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(smallWriter.GetSize(), 0U);
}


// A PUBLISH with an empty topic and a Topic Alias: the Topic Name is zero length and the alias is the topic, as section 3.3.2.3.4 gives it.
static void EncodesAndDecodesAnEmptyTopicWithATopicAlias() {
	PublishPacket packet;
	packet.topicAlias = 9U;
	packet.payload = std::span<const uint8>();
	ExpectEncodedBytes(packet, { 0x30U, 0x06U, 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x09U });

	std::vector<uint8> bytes = { 0x30U, 0x06U, 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x09U };
	Result<PublishPacket> decoded = PublishPacket::Decode(0U, std::span<const uint8>(bytes).subspan(2U));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK(decoded.Value().topic.empty());
		VHAL_CHECK_EQ(decoded.Value().topicAlias.value_or(0U), 9U);
		VHAL_CHECK_EQ(decoded.Value().payload.size(), 0U);
	}
}


// Every QoS, DUP and RETAIN combination decodes to the flags it came from, and the QoS 2 with DUP and RETAIN is byte-exact: flags 1101 in the
// fixed header (0x3D), the Packet Identifier 0x0102, and the topic "a".
static void DecodesEveryFlagCombinationAndTheDuplicateAtQualityTwo() {
	std::vector<uint8> body = { 0x00U, 0x01U, 'a', 0x01U, 0x02U, 0x00U, 'x' };
	Result<PublishPacket> decoded = PublishPacket::Decode(0x0DU, std::span<const uint8>(body));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().duplicate, true);
		VHAL_CHECK_EQ(decoded.Value().quality, QualityOfService::ExactlyOnce);
		VHAL_CHECK_EQ(decoded.Value().retain, true);
		VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 0x0102U);
		VHAL_CHECK_EQ(decoded.Value().payload.size(), 1U);
	}

	PublishPacket packet;
	packet.duplicate = true;
	packet.quality = QualityOfService::ExactlyOnce;
	packet.retain = true;
	packet.topic = "a";
	packet.packetIdentifier = 0x0102U;
	packet.payload = std::span<const uint8>(SingleByteBytes);
	ExpectEncodedBytes(packet, { 0x3DU, 0x07U, 0x00U, 0x01U, 'a', 0x01U, 0x02U, 0x00U, 'x' });
	static constexpr std::array<uint8, 16> AllFlags = { 0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x06U, 0x07U, 0x08U, 0x09U, 0x0AU, 0x0BU, 0x0CU, 0x0DU, 0x0EU, 0x0FU };
	// At QoS 0 there is no Packet Identifier, so the body is the topic, the empty properties and the payload "x".
	std::vector<uint8> bodyAtQualityZero = { 0x00U, 0x01U, 'a', 0x00U, 'x' };
	for (uint8 flags : AllFlags) {
		uint8 quality = static_cast<uint8>((flags >> 1U) & 0x03U);
		if (quality == 3U) {
			ExpectPublishDecodeStatus(flags, body, ResultStatus::invalidData);
		} else if (quality == 0U && (flags & 0x08U) != 0U) {
			ExpectPublishDecodeStatus(flags, bodyAtQualityZero, ResultStatus::protocolError);
		} else if (quality == 0U) {
			ExpectPublishDecodeStatus(flags, bodyAtQualityZero, ResultStatus::ok);
		} else {
			ExpectPublishDecodeStatus(flags, body, ResultStatus::ok);
		}
	}
}


// The rules of PUBLISH that Decode checks, each with its status. The bodies are written out with their topic, Packet Identifier and properties.
static void RefusesTheRulesOfPublish() {
	// MQTT-3.3.1-4: both QoS bits set (flags 0110) is a Malformed Packet.
	ExpectPublishDecodeStatus(0x06U, { 0x00U, 0x01U, 'a', 0x00U, 0x01U, 0x00U }, ResultStatus::invalidData);

	// MQTT-3.3.1-2: DUP 1 with QoS 0 is a Protocol Error (flags 1000).
	ExpectPublishDecodeStatus(0x08U, { 0x00U, 0x01U, 'a', 0x00U }, ResultStatus::protocolError);

	// MQTT-3.3.2-2: a Topic Name with a wildcard is a Protocol Error, for + and for #.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x03U, 'a', '/', '+', 0x00U }, ResultStatus::protocolError);
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x03U, 'a', '/', '#', 0x00U }, ResultStatus::protocolError);

	// Section 3.3.2.3.4: a zero length Topic Name with no Topic Alias is a Protocol Error.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x00U, 0x00U }, ResultStatus::protocolError);

	// MQTT-3.3.2-8: a Topic Alias of 0 is a Protocol Error, with a topic and with no topic.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, 'a', 0x03U, 0x23U, 0x00U, 0x00U }, ResultStatus::protocolError);
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x00U, 0x03U, 0x23U, 0x00U, 0x00U }, ResultStatus::protocolError);

	// MQTT-3.3.2-14: a Response Topic with a wildcard is a Protocol Error.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, 'a', 0x06U, 0x08U, 0x00U, 0x03U, 'r', '#', 't' }, ResultStatus::protocolError);

	// MQTT-2.3.1-1: a Packet Identifier of 0 at QoS 1 is a Protocol Error.
	ExpectPublishDecodeStatus(0x02U, { 0x00U, 0x01U, 'a', 0x00U, 0x00U, 0x00U }, ResultStatus::protocolError);

	// Section 2.2.2.2: a Topic Alias that repeats is a Protocol Error.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, 'a', 0x06U, 0x23U, 0x00U, 0x01U, 0x23U, 0x00U, 0x02U }, ResultStatus::protocolError);

	// Section 3.3.2.3.8: a Subscription Identifier of 0 is a Protocol Error.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, 'a', 0x02U, 0x0BU, 0x00U }, ResultStatus::protocolError);

	// Section 3.3.2.3.2: a Payload Format Indicator of 2 is a Protocol Error (the flag is 0 or 1).
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, 'a', 0x02U, 0x01U, 0x02U }, ResultStatus::protocolError);

	// A property that PUBLISH does not allow (Session Expiry Interval) is a Malformed Packet.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, 'a', 0x05U, 0x11U, 0x00U, 0x00U, 0x00U, 0x01U }, ResultStatus::invalidData);

	// A Topic Name that is not UTF-8 (a lead byte with no continuation) is a Malformed Packet.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x01U, 0xC0U, 0x00U }, ResultStatus::invalidData);

	// A body that ends before its topic is a Malformed Packet.
	ExpectPublishDecodeStatus(0x00U, { 0x00U, 0x05U, 'a' }, ResultStatus::invalidData);
}


// Encode refuses each of the same rules, with invalidData, and writes nothing.
static void EncodeRefusesTheRulesOfPublishWithoutWriting() {
	PublishPacket qualityThree;
	qualityThree.topic = "a";
	qualityThree.quality = static_cast<QualityOfService>(3U);
	ExpectEncodeRefused(qualityThree, ResultStatus::invalidData);

	PublishPacket duplicateAtQualityZero;
	duplicateAtQualityZero.topic = "a";
	duplicateAtQualityZero.duplicate = true;
	ExpectEncodeRefused(duplicateAtQualityZero, ResultStatus::invalidData);

	PublishPacket wildcardTopic;
	wildcardTopic.topic = "a/#";
	ExpectEncodeRefused(wildcardTopic, ResultStatus::invalidData);

	PublishPacket noTopicAndNoAlias;
	ExpectEncodeRefused(noTopicAndNoAlias, ResultStatus::invalidData);

	PublishPacket aliasZero;
	aliasZero.topic = "a";
	aliasZero.topicAlias = 0U;
	ExpectEncodeRefused(aliasZero, ResultStatus::invalidData);

	PublishPacket wildcardResponse;
	wildcardResponse.topic = "a";
	wildcardResponse.responseTopic = "r+";
	ExpectEncodeRefused(wildcardResponse, ResultStatus::invalidData);

	PublishPacket noIdentifier;
	noIdentifier.topic = "a";
	noIdentifier.quality = QualityOfService::AtLeastOnce;
	ExpectEncodeRefused(noIdentifier, ResultStatus::invalidData);

	static constexpr std::array<uint32, 1> ZeroIdentifier = { 0U };
	PublishPacket zeroSubscriptionIdentifier;
	zeroSubscriptionIdentifier.topic = "a";
	zeroSubscriptionIdentifier.subscriptionIdentifiers = SubscriptionIdentifierList(std::span<const uint32>(ZeroIdentifier));
	ExpectEncodeRefused(zeroSubscriptionIdentifier, ResultStatus::invalidData);

	static constexpr std::array<uint32, 1> TooLargeIdentifier = { 268435456U };
	PublishPacket largeSubscriptionIdentifier;
	largeSubscriptionIdentifier.topic = "a";
	largeSubscriptionIdentifier.subscriptionIdentifiers = SubscriptionIdentifierList(std::span<const uint32>(TooLargeIdentifier));
	ExpectEncodeRefused(largeSubscriptionIdentifier, ResultStatus::outOfRange);
}


// A PUBLISH that does not fit in the Writer returns bufferOverflow, writes nothing, and the full packet fits in exactly its size.
static void EncodeReturnsBufferOverflowWhenThePacketDoesNotFit() {
	PublishPacket packet = FullPublish();
	std::vector<uint8> expected = FullPublishBytes();
	std::vector<uint8> small(expected.size() - 1U, Sentinel);
	Writer smallWriter{ std::span<uint8>(small) };
	VHAL_CHECK_EQ(packet.Encode(smallWriter), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(smallWriter.GetSize(), 0U);
	VHAL_CHECK(small == std::vector<uint8>(expected.size() - 1U, Sentinel));
}


// A PUBLISH body cut at every length that its variable header takes is refused: the topic, the Packet Identifier and the Property Length block are
// all required, so the cut at any of the first 47 bytes is a Malformed Packet. A cut at 47 is the packet with an empty payload, which is valid.
static void DecodeOfAPublishBodyCutInTheVariableHeaderRefuses() {
	std::vector<uint8> bytes = FullPublishBytes();
	std::span<const uint8> body = std::span<const uint8>(bytes).subspan(2U);
	for (std::size_t length = 0U; length < 47U; length++) {
		ExpectPublishDecodeStatus(0x03U, std::vector<uint8>(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(length)), ResultStatus::invalidData);
	}

	ExpectPublishDecodeStatus(0x03U, std::vector<uint8>(body.begin(), body.begin() + 47), ResultStatus::ok);
}


// The acknowledgements in the short form: Remaining Length 2 is the Reason Code 0x00 with no properties, and the encoder writes it for Success with
// no properties. Each is checked with its own fixed header flags, PUBREL with 0010.
static void EncodesTheShortFormOfEachAcknowledgement() {
	PublishResponsePacket acknowledge;
	acknowledge.type = PacketType::PublishAcknowledge;
	acknowledge.packetIdentifier = 5U;
	ExpectEncodedBytes(acknowledge, { 0x40U, 0x02U, 0x00U, 0x05U });

	PublishResponsePacket received;
	received.type = PacketType::PublishReceived;
	received.packetIdentifier = 5U;
	ExpectEncodedBytes(received, { 0x50U, 0x02U, 0x00U, 0x05U });

	PublishResponsePacket release;
	release.type = PacketType::PublishRelease;
	release.packetIdentifier = 5U;
	ExpectEncodedBytes(release, { 0x62U, 0x02U, 0x00U, 0x05U });

	PublishResponsePacket complete;
	complete.type = PacketType::PublishComplete;
	complete.packetIdentifier = 5U;
	ExpectEncodedBytes(complete, { 0x70U, 0x02U, 0x00U, 0x05U });
}


// Remaining Length 2 and 3 decode: 2 is the Reason Code 0x00 with no properties, and 3 is the Reason Code alone. The full form with Success and an
// empty Property Length decodes too, though the encoder does not write it.
static void DecodesTheShortAndTheReasonOnlyForms() {
	Result<PublishResponsePacket> shortForm = PublishResponsePacket::Decode(PacketType::PublishAcknowledge, 0U, std::vector<uint8>{ 0x00U, 0x05U });
	VHAL_CHECK(shortForm.IsOk());
	if (shortForm.IsOk()) {
		VHAL_CHECK_EQ(shortForm.Value().packetIdentifier, 5U);
		VHAL_CHECK_EQ(shortForm.Value().reasonCode, ReasonCode::Success);
		VHAL_CHECK(!shortForm.Value().reasonString.has_value());
	}

	Result<PublishResponsePacket> reasonOnly = PublishResponsePacket::Decode(PacketType::PublishReceived, 0U, std::vector<uint8>{ 0x00U, 0x05U, 0x10U });
	VHAL_CHECK(reasonOnly.IsOk());
	if (reasonOnly.IsOk()) {
		VHAL_CHECK_EQ(reasonOnly.Value().reasonCode, ReasonCode::NoMatchingSubscribers);
		VHAL_CHECK(!reasonOnly.Value().reasonString.has_value());
	}

	ExpectResponseDecodeStatus(PacketType::PublishComplete, 0U, { 0x00U, 0x05U, 0x00U, 0x00U }, ResultStatus::ok);
}


// The full PUBACK, with a Reason Code, a Reason String and a User Property: Remaining Length 16, with the Property Length of 12 (5 bytes of Reason
// String and 7 of User Property).
static void EncodesAndDecodesAFullAcknowledgement() {
	PublishResponsePacket packet;
	packet.type = PacketType::PublishAcknowledge;
	packet.packetIdentifier = 0x1234U;
	packet.reasonCode = ReasonCode::NoMatchingSubscribers;
	packet.reasonString = std::string_view("ok");
	static constexpr std::array<uint8, 7> UserBytes = { 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' };
	packet.userProperties = UserPropertyView(std::span<const uint8>(UserBytes));
	ExpectEncodedBytes(packet, {
		// Fixed header: PUBACK, Remaining Length 16
		0x40U, 0x10U,
		// Packet Identifier 0x1234, Reason Code 0x10 (No matching subscribers)
		0x12U, 0x34U, 0x10U,
		// Property Length 12, the Reason String "ok", and the User Property "k" = "v"
		0x0CU,
		0x1FU, 0x00U, 0x02U, 'o', 'k',
		0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v'
	});

	std::vector<uint8> bytes = { 0x12U, 0x34U, 0x10U, 0x0CU, 0x1FU, 0x00U, 0x02U, 'o', 'k', 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' };
	Result<PublishResponsePacket> decoded = PublishResponsePacket::Decode(PacketType::PublishAcknowledge, 0U, std::span<const uint8>(bytes));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 0x1234U);
		VHAL_CHECK_EQ(decoded.Value().reasonCode, ReasonCode::NoMatchingSubscribers);
		VHAL_CHECK_EQ(decoded.Value().reasonString.value_or(std::string_view()), std::string_view("ok"));
	}
}


// The full form of PUBREC with a Reason Code and no properties is Remaining Length 4 (the Property Length byte is written as 0), and the encoder
// takes the full form for any reason other than Success.
static void EncodesTheFullFormForAReasonWithoutProperties() {
	PublishResponsePacket packet;
	packet.type = PacketType::PublishReceived;
	packet.packetIdentifier = 5U;
	packet.reasonCode = ReasonCode::QuotaExceeded;
	ExpectEncodedBytes(packet, { 0x50U, 0x04U, 0x00U, 0x05U, 0x97U, 0x00U });
}


// The reason codes that each acknowledgement may carry, from section 2.4 and the Packet column of its section: PUBACK and PUBREC take the codes of
// the publish, PUBREL and PUBCOMP only 0x00 and 0x92. Each allowed code encodes and decodes, and a code that is not allowed is refused.
static void ReasonCodesOfEachAcknowledgementFollowSectionTwoFour() {
	static constexpr std::array<uint8, 9> PublishCodes = { 0x00U, 0x10U, 0x80U, 0x83U, 0x87U, 0x90U, 0x91U, 0x97U, 0x99U };
	for (uint8 code : PublishCodes) {
		ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U, 0x05U, code }, ResultStatus::ok);
		ExpectResponseDecodeStatus(PacketType::PublishReceived, 0U, { 0x00U, 0x05U, code }, ResultStatus::ok);
	}

	static constexpr std::array<uint8, 2> ReleaseCodes = { 0x00U, 0x92U };
	for (uint8 code : ReleaseCodes) {
		ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x02U, { 0x00U, 0x05U, code }, ResultStatus::ok);
		ExpectResponseDecodeStatus(PacketType::PublishComplete, 0U, { 0x00U, 0x05U, code }, ResultStatus::ok);
	}

	// Codes that a PUBACK may not carry: a Packet Identifier not found, a Topic Filter or a QoS code, and a Packet Identifier in use for PUBREL.
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U, 0x05U, 0x92U }, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U, 0x05U, 0x02U }, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishReceived, 0U, { 0x00U, 0x05U, 0x11U }, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x02U, { 0x00U, 0x05U, 0x10U }, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishComplete, 0U, { 0x00U, 0x05U, 0x80U }, ResultStatus::protocolError);

	// Encode refuses a code that the packet may not carry, and writes nothing.
	PublishResponsePacket release;
	release.type = PacketType::PublishRelease;
	release.packetIdentifier = 5U;
	release.reasonCode = ReasonCode::NoMatchingSubscribers;
	ExpectEncodeRefused(release, ResultStatus::invalidData);
}


// PUBREL takes the flags 0010 (MQTT-3.6.1-1). Any other flags, including those of the other three, are refused as malformed, with invalidData.
static void RefusesAPubrelWithWrongFlags() {
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x00U, { 0x00U, 0x05U }, ResultStatus::invalidData);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x03U, { 0x00U, 0x05U }, ResultStatus::invalidData);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x0FU, { 0x00U, 0x05U }, ResultStatus::invalidData);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x02U, { 0x00U, 0x05U }, ResultStatus::ok);
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0x02U, { 0x00U, 0x05U }, ResultStatus::invalidData);
	ExpectResponseDecodeStatus(PacketType::PublishComplete, 0x02U, { 0x00U, 0x05U }, ResultStatus::invalidData);
}


// A Packet Identifier of 0 is a Protocol Error when decoded, and refused without writing when encoded. The body must hold the identifier, and a
// body that is one byte long is a Malformed Packet.
static void RefusesAnAcknowledgementWithoutAnIdentifier() {
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U, 0x00U }, ResultStatus::protocolError);
	ExpectResponseDecodeStatus(PacketType::PublishRelease, 0x02U, { 0x00U }, ResultStatus::invalidData);

	PublishResponsePacket packet;
	packet.type = PacketType::PublishComplete;
	packet.packetIdentifier = 0U;
	ExpectEncodeRefused(packet, ResultStatus::invalidData);
}


// The properties of an acknowledgement: a Server Reference is not allowed in it (a Malformed Packet), a trailing byte after the properties is a
// Malformed Packet, and an empty Reason String is allowed.
static void RefusesThePropertiesOfAnAcknowledgement() {
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U, 0x05U, 0x00U, 0x03U, 0x1CU, 0x00U, 0x00U }, ResultStatus::invalidData);
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U, 0x05U, 0x00U, 0x00U, 0xFFU }, ResultStatus::invalidData);
	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U, 0x05U, 0x00U, 0x03U, 0x1FU, 0x00U, 0x00U }, ResultStatus::ok);
}


// Every byte of the full PUBLISH body cut at each length that the variable header takes is checked above. Here the acknowledgement bodies are cut
// at every length that is not one of its forms, which is 2, 3 or a Property Length block that runs to the end.
static void DecodeOfAnAcknowledgementCutAtEveryLengthRefuses() {
	std::vector<uint8> full = { 0x00U, 0x05U, 0x10U, 0x0CU, 0x1FU, 0x00U, 0x02U, 'o', 'k', 0x26U, 0x00U, 0x01U, 'k', 0x00U, 0x01U, 'v' };
	for (std::size_t length = 0U; length < full.size(); length++) {
		std::vector<uint8> cut(full.begin(), full.begin() + static_cast<std::ptrdiff_t>(length));
		if (length == 2U || length == 3U) {
			continue;
		}

		Result<PublishResponsePacket> result = PublishResponsePacket::Decode(PacketType::PublishAcknowledge, 0U, std::span<const uint8>(cut));
		VHAL_CHECK(result.IsErr());
	}

	ExpectResponseDecodeStatus(PacketType::PublishAcknowledge, 0U, { 0x00U }, ResultStatus::invalidData);
}


int main() {
	EncodesTheFullPublishByteForByte();
	DecodesTheFullPublishWithEveryField();
	EncodesTheMinimalPublishByteForByte();
	EncodeHeadWritesEverythingButThePayload();
	EncodesAndDecodesAnEmptyTopicWithATopicAlias();
	DecodesEveryFlagCombinationAndTheDuplicateAtQualityTwo();
	RefusesTheRulesOfPublish();
	EncodeRefusesTheRulesOfPublishWithoutWriting();
	EncodeReturnsBufferOverflowWhenThePacketDoesNotFit();
	DecodeOfAPublishBodyCutInTheVariableHeaderRefuses();
	EncodesTheShortFormOfEachAcknowledgement();
	DecodesTheShortAndTheReasonOnlyForms();
	EncodesAndDecodesAFullAcknowledgement();
	EncodesTheFullFormForAReasonWithoutProperties();
	ReasonCodesOfEachAcknowledgementFollowSectionTwoFour();
	RefusesAPubrelWithWrongFlags();
	RefusesAnAcknowledgementWithoutAnIdentifier();
	RefusesThePropertiesOfAnAcknowledgement();
	DecodeOfAnAcknowledgementCutAtEveryLengthRefuses();
	return VhalCheck::Finish("TestVersion5PublishPackets");
}
