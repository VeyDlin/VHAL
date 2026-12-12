// The SUBSCRIBE, SUBACK, UNSUBSCRIBE and UNSUBACK packets of MQTT 3.1.1 sections 3.8 to 3.11: the byte-exact encodings of the spec's
// examples, the decoding of those examples, the round trips with one and with several entries (the decoded list iterates to the encoded
// entries, and encoding the decoded packet gives the same bytes), each MUST rule with its own failing case in Decode and in Encode, the body
// cut short at every length, the trailing bytes, the Encode refusals (which write nothing), and the refusal of Version5. The expected bytes
// are written out by hand from the layouts in the spec, not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/SubscribePacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>


using Mqtt::FixedHeader;
using Mqtt::ProtocolVersion;
using Mqtt::QualityOfService;
using Mqtt::SubscribeAcknowledgePacket;
using Mqtt::SubscribeFlags;
using Mqtt::SubscribePacket;
using Mqtt::SubscribeReturnCode;
using Mqtt::Subscription;
using Mqtt::SubscriptionList;
using Mqtt::TopicFilterList;
using Mqtt::UnsubscribeAcknowledgePacket;
using Mqtt::UnsubscribeFlags;
using Mqtt::UnsubscribePacket;
using Mqtt::Writer;


static_assert(std::input_iterator<SubscriptionList::Iterator>);
static_assert(std::ranges::input_range<const SubscriptionList>);
static_assert(std::input_iterator<TopicFilterList::Iterator>);
static_assert(std::ranges::input_range<const TopicFilterList>);


static constexpr uint8 Sentinel = 0xEEU;

// The entries of the spec's examples: "a/b" with QoS 1, and "c/d" with QoS 2 (MQTT 3.1.1 section 3.8.3.1).
static constexpr std::array<Subscription, 2> ExampleSubscriptions = {
	Subscription{ "a/b", QualityOfService::AtLeastOnce },
	Subscription{ "c/d", QualityOfService::ExactlyOnce }
};

// The same two filters for an UNSUBSCRIBE (MQTT 3.1.1 section 3.10.3.1).
static constexpr std::array<std::string_view, 2> ExampleFilters = { "a/b", "c/d" };

// Three entries with each QoS, and wildcards in the filters, for the round trips.
static constexpr std::array<Subscription, 3> ManySubscriptions = {
	Subscription{ "a", QualityOfService::AtMostOnce },
	Subscription{ "sport/+/player1", QualityOfService::AtLeastOnce },
	Subscription{ "sport/#", QualityOfService::ExactlyOnce }
};

static constexpr std::array<std::string_view, 3> ManyFilters = { "a", "sport/+", "sport/#" };

// The SUBSCRIBE of MQTT 3.1.1 section 3.8.2.1 and 3.8.3.1: Packet Identifier 10, then "a/b" with QoS 1 and "c/d" with QoS 2. The
// Remaining Length is 2 for the identifier plus 6 and 6 for the entries.
static const std::vector<uint8> SubscribeExampleBytes = {
	0x82, 0x0E,
	0x00, 0x0A,
	0x00, 0x03, 'a', '/', 'b', 0x01,
	0x00, 0x03, 'c', '/', 'd', 0x02
};

// The SUBACK of MQTT 3.1.1 section 3.9.3.1: the Packet Identifier 10 of the example above, and the return codes "Success - Maximum QoS 0",
// "Success - Maximum QoS 2" and "Failure". The Remaining Length is 2 plus 3.
static const std::vector<uint8> SubscribeAcknowledgeExampleBytes = {
	0x90, 0x05,
	0x00, 0x0A,
	0x00, 0x02, 0x80
};

// The UNSUBSCRIBE of MQTT 3.1.1 section 3.10.3.1: Packet Identifier 10, then "a/b" and "c/d", with no Requested QoS. The Remaining Length
// is 2 plus 5 and 5.
static const std::vector<uint8> UnsubscribeExampleBytes = {
	0xA2, 0x0C,
	0x00, 0x0A,
	0x00, 0x03, 'a', '/', 'b',
	0x00, 0x03, 'c', '/', 'd'
};

// The UNSUBACK of MQTT 3.1.1 section 3.11.2: Packet Identifier 10, with the Remaining Length of 2.
static const std::vector<uint8> UnsubscribeAcknowledgeExampleBytes = {
	0xB0, 0x02,
	0x00, 0x0A
};


// The body of a packet whose fixed header is two bytes: the bytes after the first two.
static std::span<const uint8> BodyOf(const std::vector<uint8>& packet) {
	return std::span<const uint8>(packet).subspan(2U);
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


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// The two-byte length and the characters of a Topic Filter (MQTT 3.1.1 section 1.5.3). The bytes are appended as they are, so a test can
// put a bad string in the body.
static void AppendFilter(std::vector<uint8>& bytes, std::string_view filter) {
	bytes.push_back(static_cast<uint8>(filter.size() >> 8U));
	bytes.push_back(static_cast<uint8>(filter.size() & 0xFFU));
	for (char character : filter) {
		bytes.push_back(static_cast<uint8>(character));
	}
}


// The body of a SUBSCRIBE with Packet Identifier 10 and one entry: the filter, then the Requested QoS byte as given.
static std::vector<uint8> SubscribeBodyWith(std::string_view filter, uint8 requestedQuality) {
	std::vector<uint8> body = { 0x00, 0x0A };
	AppendFilter(body, filter);
	body.push_back(requestedQuality);
	return body;
}


// The body of an UNSUBSCRIBE with Packet Identifier 10 and one filter.
static std::vector<uint8> UnsubscribeBodyWith(std::string_view filter) {
	std::vector<uint8> body = { 0x00, 0x0A };
	AppendFilter(body, filter);
	return body;
}


// Encodes a packet into a buffer of exactly the size of the expected bytes, and checks the bytes.
template<typename TPacket>
static void ExpectEncodedBytes(const TPacket& packet, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// Encodes a packet into a buffer that is one byte smaller than the packet, and checks that the call returns bufferOverflow, writes
// nothing and leaves the buffer as it was.
template<typename TPacket>
static void ExpectTooSmallBufferWritesNothing(const TPacket& packet, std::size_t packetSize) {
	std::vector<uint8> buffer(packetSize - 1U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


// Encodes a packet into a buffer, and checks that the call returns the expected refusal and writes nothing.
template<typename TPacket>
static void ExpectEncodeRefused(const TPacket& packet, ResultStatus expected) {
	std::vector<uint8> buffer(64U, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), expected);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


// Checks that two lists yield the same entries in the same order, and that they have the same count.
static void ExpectSameSubscriptions(const SubscriptionList& expected, const SubscriptionList& actual) {
	VHAL_CHECK_EQ(actual.GetCount(), expected.GetCount());
	SubscriptionList::Iterator actualIterator = actual.begin();
	for (Subscription expectedEntry : expected) {
		VHAL_CHECK(actualIterator != actual.end());
		if (actualIterator == actual.end()) {
			return;
		}

		Subscription actualEntry = *actualIterator;
		VHAL_CHECK(actualEntry.filter == expectedEntry.filter);
		VHAL_CHECK_EQ(actualEntry.quality, expectedEntry.quality);
		++actualIterator;
	}

	VHAL_CHECK(actualIterator == actual.end());
}


// Checks that two lists of filters yield the same filters in the same order, and that they have the same count.
static void ExpectSameFilters(const TopicFilterList& expected, const TopicFilterList& actual) {
	VHAL_CHECK_EQ(actual.GetCount(), expected.GetCount());
	TopicFilterList::Iterator actualIterator = actual.begin();
	for (std::string_view expectedFilter : expected) {
		VHAL_CHECK(actualIterator != actual.end());
		if (actualIterator == actual.end()) {
			return;
		}

		VHAL_CHECK(*actualIterator == expectedFilter);
		++actualIterator;
	}

	VHAL_CHECK(actualIterator == actual.end());
}


// Decodes a SUBSCRIBE body with the given flags, and checks the status.
static void ExpectSubscribeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	VHAL_CHECK_EQ(StatusOf(SubscribePacket::Decode(ProtocolVersion::Version311, flags, std::span<const uint8>(body))), expected);
}


static void ExpectSubscribeAcknowledgeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	VHAL_CHECK_EQ(StatusOf(SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, flags, std::span<const uint8>(body))), expected);
}


static void ExpectUnsubscribeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	VHAL_CHECK_EQ(StatusOf(UnsubscribePacket::Decode(ProtocolVersion::Version311, flags, std::span<const uint8>(body))), expected);
}


static void ExpectUnsubscribeAcknowledgeStatus(uint8 flags, const std::vector<uint8>& body, ResultStatus expected) {
	VHAL_CHECK_EQ(StatusOf(UnsubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, flags, std::span<const uint8>(body))), expected);
}


// Encodes a SUBSCRIBE into a buffer of the size it needs, decodes its body, checks that the decoded list iterates to the entries that
// were encoded, and checks that encoding the decoded packet gives the same bytes.
static void ExpectSubscribeRoundTrip(const SubscribePacket& packet) {
	Result<uint32> remainingLength = packet.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsErr()) {
		return;
	}

	std::size_t headerSize = FixedHeader::GetEncodedSize(remainingLength.Value());
	std::vector<uint8> buffer(headerSize + remainingLength.Value(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), buffer.size());

	Result<SubscribePacket> decoded = SubscribePacket::Decode(ProtocolVersion::Version311, SubscribeFlags, std::span<const uint8>(buffer).subspan(headerSize));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsErr()) {
		return;
	}

	VHAL_CHECK_EQ(decoded.Value().packetIdentifier, packet.packetIdentifier);
	ExpectSameSubscriptions(packet.subscriptions, decoded.Value().subscriptions);

	std::vector<uint8> again(buffer.size(), Sentinel);
	Writer againWriter{ std::span<uint8>(again) };
	VHAL_CHECK_EQ(decoded.Value().Encode(ProtocolVersion::Version311, againWriter), ResultStatus::ok);
	VHAL_CHECK(again == buffer);
}


// The same for an UNSUBSCRIBE.
static void ExpectUnsubscribeRoundTrip(const UnsubscribePacket& packet) {
	Result<uint32> remainingLength = packet.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsErr()) {
		return;
	}

	std::size_t headerSize = FixedHeader::GetEncodedSize(remainingLength.Value());
	std::vector<uint8> buffer(headerSize + remainingLength.Value(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), ResultStatus::ok);

	Result<UnsubscribePacket> decoded = UnsubscribePacket::Decode(ProtocolVersion::Version311, UnsubscribeFlags, std::span<const uint8>(buffer).subspan(headerSize));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsErr()) {
		return;
	}

	VHAL_CHECK_EQ(decoded.Value().packetIdentifier, packet.packetIdentifier);
	ExpectSameFilters(packet.filters, decoded.Value().filters);

	std::vector<uint8> again(buffer.size(), Sentinel);
	Writer againWriter{ std::span<uint8>(again) };
	VHAL_CHECK_EQ(decoded.Value().Encode(ProtocolVersion::Version311, againWriter), ResultStatus::ok);
	VHAL_CHECK(again == buffer);
}


// ---------------------------------------------------------------------------------------------------------------------
// Byte-exact encodings (MQTT 3.1.1 sections 3.8.2, 3.8.3, 3.9.3, 3.10.3, 3.11.2)

static void EncodesTheSubscribeExampleByteForByte() {
	const SubscribePacket packet{ 10U, SubscriptionList{ ExampleSubscriptions } };
	Result<uint32> remainingLength = packet.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsOk()) {
		VHAL_CHECK_EQ(remainingLength.Value(), 14U);
	}

	ExpectEncodedBytes(packet, SubscribeExampleBytes);
}


static void EncodesTheSubscribeAcknowledgeExampleByteForByte() {
	const std::array<uint8, 3> codes = { 0x00, 0x02, 0x80 };
	const SubscribeAcknowledgePacket packet{ 10U, codes };
	ExpectEncodedBytes(packet, SubscribeAcknowledgeExampleBytes);
}


static void EncodesTheUnsubscribeExampleByteForByte() {
	const UnsubscribePacket packet{ 10U, TopicFilterList{ ExampleFilters } };
	Result<uint32> remainingLength = packet.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsOk()) {
		VHAL_CHECK_EQ(remainingLength.Value(), 12U);
	}

	ExpectEncodedBytes(packet, UnsubscribeExampleBytes);
}


static void EncodesTheUnsubscribeAcknowledgeExampleByteForByte() {
	const UnsubscribeAcknowledgePacket packet{ 10U };
	ExpectEncodedBytes(packet, UnsubscribeAcknowledgeExampleBytes);
}


// ---------------------------------------------------------------------------------------------------------------------
// Decoding the examples

static void DecodesTheSubscribeExample() {
	Result<SubscribePacket> decoded = SubscribePacket::Decode(ProtocolVersion::Version311, SubscribeFlags, BodyOf(SubscribeExampleBytes));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsErr()) {
		return;
	}

	VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 10U);
	const SubscriptionList expected{ ExampleSubscriptions };
	ExpectSameSubscriptions(expected, decoded.Value().subscriptions);
}


static void DecodesTheSubscribeAcknowledgeExample() {
	Result<SubscribeAcknowledgePacket> decoded = SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, BodyOf(SubscribeAcknowledgeExampleBytes));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsErr()) {
		return;
	}

	VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 10U);
	VHAL_CHECK_EQ(decoded.Value().returnCodes.size(), 3U);
	VHAL_CHECK_EQ(decoded.Value().returnCodes[0], static_cast<uint8>(SubscribeReturnCode::MaximumQualityOfServiceZero));
	VHAL_CHECK_EQ(decoded.Value().returnCodes[1], static_cast<uint8>(SubscribeReturnCode::MaximumQualityOfServiceTwo));
	VHAL_CHECK_EQ(decoded.Value().returnCodes[2], static_cast<uint8>(SubscribeReturnCode::Failure));
}


static void DecodesTheUnsubscribeExample() {
	Result<UnsubscribePacket> decoded = UnsubscribePacket::Decode(ProtocolVersion::Version311, UnsubscribeFlags, BodyOf(UnsubscribeExampleBytes));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsErr()) {
		return;
	}

	VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 10U);
	const TopicFilterList expected{ ExampleFilters };
	ExpectSameFilters(expected, decoded.Value().filters);
}


static void DecodesTheUnsubscribeAcknowledgeExample() {
	Result<UnsubscribeAcknowledgePacket> decoded = UnsubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, BodyOf(UnsubscribeAcknowledgeExampleBytes));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsErr()) {
		return;
	}

	VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 10U);
}


// The decoded filters and return codes are views into the body, not copies.
static void DecodedFieldsAreViewsIntoTheBody() {
	std::span<const uint8> body = BodyOf(SubscribeExampleBytes);
	Result<SubscribePacket> subscribe = SubscribePacket::Decode(ProtocolVersion::Version311, SubscribeFlags, body);
	VHAL_CHECK(subscribe.IsOk());
	if (subscribe.IsOk()) {
		Subscription first = *subscribe.Value().subscriptions.begin();
		VHAL_CHECK(first.filter.data() == reinterpret_cast<const char*>(body.data() + 4U));
	}

	std::span<const uint8> acknowledgeBody = BodyOf(SubscribeAcknowledgeExampleBytes);
	Result<SubscribeAcknowledgePacket> acknowledge = SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, acknowledgeBody);
	VHAL_CHECK(acknowledge.IsOk());
	if (acknowledge.IsOk()) {
		VHAL_CHECK(acknowledge.Value().returnCodes.data() == acknowledgeBody.data() + 2U);
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// Round trips

static void RoundTripsOneSubscriptionOfEachQuality() {
	const std::array<uint16, 3> identifiers = { 1U, 0x1234U, 0xFFFFU };
	const std::array<QualityOfService, 3> qualities = { QualityOfService::AtMostOnce, QualityOfService::AtLeastOnce, QualityOfService::ExactlyOnce };
	for (uint16 identifier : identifiers) {
		for (QualityOfService quality : qualities) {
			const std::array<Subscription, 1> one = { Subscription{ "sport/#", quality } };
			ExpectSubscribeRoundTrip(SubscribePacket{ identifier, SubscriptionList{ one } });
		}
	}
}


static void RoundTripsSeveralSubscriptionsAndReencodesThemToTheSameBytes() {
	ExpectSubscribeRoundTrip(SubscribePacket{ 10U, SubscriptionList{ ManySubscriptions } });
	ExpectSubscribeRoundTrip(SubscribePacket{ 10U, SubscriptionList{ ExampleSubscriptions } });
}


static void RoundTripsOneAndSeveralUnsubscribeFilters() {
	const std::array<std::string_view, 1> one = { "a/+/c" };
	ExpectUnsubscribeRoundTrip(UnsubscribePacket{ 1U, TopicFilterList{ one } });
	ExpectUnsubscribeRoundTrip(UnsubscribePacket{ 0xFFFFU, TopicFilterList{ ManyFilters } });
}


static void RoundTripsEveryReturnCode() {
	const std::array<uint8, 4> codes = { 0x00, 0x01, 0x02, 0x80 };
	const SubscribeAcknowledgePacket packet{ 0xABCDU, codes };
	Result<uint32> remainingLength = packet.GetRemainingLength(ProtocolVersion::Version311);
	VHAL_CHECK(remainingLength.IsOk());
	if (remainingLength.IsErr()) {
		return;
	}

	std::vector<uint8> buffer(FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	VHAL_CHECK_EQ(packet.Encode(ProtocolVersion::Version311, writer), ResultStatus::ok);
	Result<SubscribeAcknowledgePacket> decoded = SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, BodyOf(buffer));
	VHAL_CHECK(decoded.IsOk());
	if (decoded.IsOk()) {
		VHAL_CHECK_EQ(decoded.Value().packetIdentifier, 0xABCDU);
		VHAL_CHECK(std::ranges::equal(decoded.Value().returnCodes, codes));
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// The lists

static void ListsReportTheirCount() {
	const SubscriptionList toSend{ ManySubscriptions };
	VHAL_CHECK_EQ(toSend.GetCount(), ManySubscriptions.size());

	const SubscriptionList empty{ std::span<const Subscription>() };
	VHAL_CHECK_EQ(empty.GetCount(), 0U);

	const TopicFilterList filtersToSend{ ManyFilters };
	VHAL_CHECK_EQ(filtersToSend.GetCount(), ManyFilters.size());

	Result<SubscribePacket> subscribe = SubscribePacket::Decode(ProtocolVersion::Version311, SubscribeFlags, BodyOf(SubscribeExampleBytes));
	VHAL_CHECK(subscribe.IsOk());
	if (subscribe.IsOk()) {
		VHAL_CHECK_EQ(subscribe.Value().subscriptions.GetCount(), 2U);
	}

	Result<UnsubscribePacket> unsubscribe = UnsubscribePacket::Decode(ProtocolVersion::Version311, UnsubscribeFlags, BodyOf(UnsubscribeExampleBytes));
	VHAL_CHECK(unsubscribe.IsOk());
	if (unsubscribe.IsOk()) {
		VHAL_CHECK_EQ(unsubscribe.Value().filters.GetCount(), 2U);
	}
}


// ---------------------------------------------------------------------------------------------------------------------
// SUBSCRIBE: the MUST rules in Decode

static void SubscribeDecodeRefusesFlagsThatAreNotTwo() {
	const std::vector<uint8> body = SubscribeBodyWith("a", 0x00);
	ExpectSubscribeStatus(0x00U, body, ResultStatus::protocolError);
	ExpectSubscribeStatus(0x01U, body, ResultStatus::protocolError);
	ExpectSubscribeStatus(0x03U, body, ResultStatus::protocolError);
	ExpectSubscribeStatus(0x0AU, body, ResultStatus::protocolError);
	ExpectSubscribeStatus(0x0FU, body, ResultStatus::protocolError);
	ExpectSubscribeStatus(SubscribeFlags, body, ResultStatus::ok);
}


static void SubscribeDecodeRefusesPacketIdentifierZero() {
	std::vector<uint8> body = SubscribeBodyWith("a", 0x00);
	body[0] = 0x00;
	body[1] = 0x00;
	ExpectSubscribeStatus(SubscribeFlags, body, ResultStatus::protocolError);
}


// MQTT 3.8.3, MQTT-3.8.3-3: a body with no Topic Filter / QoS pair is a protocol violation.
static void SubscribeDecodeRefusesNoFilter() {
	const std::vector<uint8> body = { 0x00, 0x0A };
	ExpectSubscribeStatus(SubscribeFlags, body, ResultStatus::protocolError);
}


// MQTT 3.8.3, MQTT-3.8.3-4: the upper six bits of the Requested QoS are reserved and must be 0.
static void SubscribeDecodeRefusesReservedBitsOfTheRequestedQuality() {
	const std::array<uint8, 8> reserved = { 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0xFC, 0x05 };
	for (uint8 requestedQuality : reserved) {
		ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("a/b", requestedQuality), ResultStatus::protocolError);
	}
}


// MQTT 3.8.3, MQTT-3.8.3-4: the QoS must be 0, 1 or 2.
static void SubscribeDecodeRefusesQualityThree() {
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("a/b", 0x03), ResultStatus::protocolError);
}


// MQTT 4.7.1 and 4.7.3: a Topic Filter is at least one character, with each wildcard as the whole of its level and # last.
static void SubscribeDecodeRefusesInvalidFilters() {
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("", 0x00), ResultStatus::protocolError);
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("a+b", 0x00), ResultStatus::protocolError);
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("a/+b", 0x00), ResultStatus::protocolError);
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("a/b#", 0x00), ResultStatus::protocolError);
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("a/#/b", 0x00), ResultStatus::protocolError);
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith("#/a", 0x00), ResultStatus::protocolError);
}


// MQTT 3.8.3, MQTT-3.8.3-1 and 1.5.3: a filter is a UTF-8 string with no U+0000.
static void SubscribeDecodeRefusesAFilterThatIsNotAValidString() {
	const std::vector<uint8> notUtf8 = { 0x00, 0x0A, 0x00, 0x01, 0xC3, 0x00 };
	ExpectSubscribeStatus(SubscribeFlags, notUtf8, ResultStatus::invalidData);

	std::string_view withNull("a\0b", 3U);
	ExpectSubscribeStatus(SubscribeFlags, SubscribeBodyWith(withNull, 0x00), ResultStatus::invalidData);
}


// A body that ends inside an entry is malformed. A body that ends at an entry boundary is a shorter packet, and is tested with the cuts.
static void SubscribeDecodeRefusesEveryShortBody() {
	const std::span<const uint8> body = BodyOf(SubscribeExampleBytes);
	for (std::size_t length = 0U; length < body.size(); length++) {
		std::span<const uint8> cut = body.first(length);
		if (length == 2U) {
			VHAL_CHECK_EQ(StatusOf(SubscribePacket::Decode(ProtocolVersion::Version311, SubscribeFlags, cut)), ResultStatus::protocolError);
		} else if (length == 8U) {
			// One whole entry: a valid SUBSCRIBE with one filter, "a/b" with QoS 1.
			Result<SubscribePacket> shorter = SubscribePacket::Decode(ProtocolVersion::Version311, SubscribeFlags, cut);
			VHAL_CHECK(shorter.IsOk());
			if (shorter.IsOk()) {
				const std::array<Subscription, 1> first = { ExampleSubscriptions[0] };
				ExpectSameSubscriptions(SubscriptionList{ first }, shorter.Value().subscriptions);
			}
		} else {
			VHAL_CHECK_EQ(StatusOf(SubscribePacket::Decode(ProtocolVersion::Version311, SubscribeFlags, cut)), ResultStatus::invalidData);
		}
	}
}


// Bytes after the last entry are read as the start of another entry, which is too short to be one.
static void SubscribeDecodeRefusesATrailingByte() {
	std::vector<uint8> body(BodyOf(SubscribeExampleBytes).begin(), BodyOf(SubscribeExampleBytes).end());
	body.push_back(0x01);
	ExpectSubscribeStatus(SubscribeFlags, body, ResultStatus::invalidData);
}


// ---------------------------------------------------------------------------------------------------------------------
// SUBSCRIBE: the MUST rules in Encode

static void SubscribeEncodeRefusesInvalidFieldsWithoutWriting() {
	const std::array<Subscription, 1> none = { Subscription{ "a", QualityOfService::AtMostOnce } };
	const std::array<Subscription, 1> badFilter = { Subscription{ "a/#/b", QualityOfService::AtMostOnce } };
	const std::array<Subscription, 1> emptyFilter = { Subscription{ "", QualityOfService::AtMostOnce } };
	const std::array<Subscription, 1> qualityThree = { Subscription{ "a", static_cast<QualityOfService>(3U) } };
	const std::array<Subscription, 1> qualityReserved = { Subscription{ "a", static_cast<QualityOfService>(4U) } };

	// MQTT 2.3.1, MQTT-2.3.1-1: the Packet Identifier is not 0.
	ExpectEncodeRefused(SubscribePacket{ 0U, SubscriptionList{ none } }, ResultStatus::invalidData);

	// MQTT 3.8.3, MQTT-3.8.3-3: at least one Topic Filter / QoS pair.
	ExpectEncodeRefused(SubscribePacket{ 10U, SubscriptionList{ std::span<const Subscription>() } }, ResultStatus::invalidData);

	// MQTT 4.7.1 and 4.7.3: a valid Topic Filter.
	ExpectEncodeRefused(SubscribePacket{ 10U, SubscriptionList{ badFilter } }, ResultStatus::invalidData);
	ExpectEncodeRefused(SubscribePacket{ 10U, SubscriptionList{ emptyFilter } }, ResultStatus::invalidData);

	// MQTT 3.8.3, MQTT-3.8.3-4: the QoS must be 0, 1 or 2.
	ExpectEncodeRefused(SubscribePacket{ 10U, SubscriptionList{ qualityThree } }, ResultStatus::invalidData);
	ExpectEncodeRefused(SubscribePacket{ 10U, SubscriptionList{ qualityReserved } }, ResultStatus::invalidData);

	// The refusal of GetRemainingLength is the same refusal.
	const SubscribePacket noIdentifier{ 0U, SubscriptionList{ none } };
	VHAL_CHECK_EQ(StatusOf(noIdentifier.GetRemainingLength(ProtocolVersion::Version311)), ResultStatus::invalidData);
}


static void SubscribeEncodeWritesNothingWhenItDoesNotFit() {
	const SubscribePacket packet{ 10U, SubscriptionList{ ExampleSubscriptions } };
	ExpectTooSmallBufferWritesNothing(packet, SubscribeExampleBytes.size());
}


// ---------------------------------------------------------------------------------------------------------------------
// SUBACK

// MQTT 2.2.2, Table 2.2: the SUBACK flags are 0000.
static void SubscribeAcknowledgeDecodeRefusesFlagsThatAreNotZero() {
	const std::vector<uint8> body = { 0x00, 0x0A, 0x00, 0x02, 0x80 };
	ExpectSubscribeAcknowledgeStatus(0x01U, body, ResultStatus::protocolError);
	ExpectSubscribeAcknowledgeStatus(0x02U, body, ResultStatus::protocolError);
	ExpectSubscribeAcknowledgeStatus(0x0FU, body, ResultStatus::protocolError);
}


// MQTT 2.3.1, MQTT-2.3.1-7: the SUBACK carries the Packet Identifier of a SUBSCRIBE, which is not 0.
static void SubscribeAcknowledgeDecodeRefusesPacketIdentifierZero() {
	const std::vector<uint8> body = { 0x00, 0x00, 0x00 };
	ExpectSubscribeAcknowledgeStatus(0U, body, ResultStatus::protocolError);
}


// MQTT 3.8.4, MQTT-3.8.4-5: a return code for each Topic Filter, and a SUBSCRIBE has at least one.
static void SubscribeAcknowledgeDecodeRefusesNoReturnCode() {
	const std::vector<uint8> body = { 0x00, 0x0A };
	ExpectSubscribeAcknowledgeStatus(0U, body, ResultStatus::protocolError);
}


// MQTT 3.9.3, MQTT-3.9.3-2: the values other than 0x00, 0x01, 0x02 and 0x80 are reserved and must not be used.
static void SubscribeAcknowledgeDecodeRefusesReservedReturnCodes() {
	const std::array<uint8, 6> reserved = { 0x03, 0x04, 0x10, 0x7F, 0x81, 0xFF };
	for (uint8 code : reserved) {
		const std::vector<uint8> body = { 0x00, 0x0A, 0x00, code };
		ExpectSubscribeAcknowledgeStatus(0U, body, ResultStatus::protocolError);
	}
}


// A SUBACK may have any number of return codes, so a cut at a code boundary is a shorter SUBACK. A body shorter than the Packet Identifier
// is malformed, and a body with the identifier and no code is refused by the MUST of MQTT 3.8.4.
static void SubscribeAcknowledgeDecodeReadsEveryCutAsAShorterPacket() {
	const std::span<const uint8> body = BodyOf(SubscribeAcknowledgeExampleBytes);
	for (std::size_t length = 0U; length < body.size(); length++) {
		std::span<const uint8> cut = body.first(length);
		if (length < 2U) {
			VHAL_CHECK_EQ(StatusOf(SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, cut)), ResultStatus::invalidData);
		} else if (length == 2U) {
			VHAL_CHECK_EQ(StatusOf(SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, cut)), ResultStatus::protocolError);
		} else {
			Result<SubscribeAcknowledgePacket> shorter = SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version311, 0U, cut);
			VHAL_CHECK(shorter.IsOk());
			if (shorter.IsOk()) {
				VHAL_CHECK_EQ(shorter.Value().returnCodes.size(), length - 2U);
				VHAL_CHECK(std::ranges::equal(shorter.Value().returnCodes, body.subspan(2U, length - 2U)));
			}
		}
	}
}


// MQTT 2.3.1, MQTT-2.3.1-7, MQTT 3.9.3, MQTT-3.9.3-2, and MQTT 3.8.4, MQTT-3.8.4-5 for Encode.
static void SubscribeAcknowledgeEncodeRefusesInvalidFieldsWithoutWriting() {
	const std::array<uint8, 1> code = { 0x00 };
	const std::array<uint8, 1> reserved = { 0x03 };
	ExpectEncodeRefused(SubscribeAcknowledgePacket{ 0U, code }, ResultStatus::invalidData);
	ExpectEncodeRefused(SubscribeAcknowledgePacket{ 10U, std::span<const uint8>() }, ResultStatus::invalidData);
	ExpectEncodeRefused(SubscribeAcknowledgePacket{ 10U, reserved }, ResultStatus::invalidData);
}


static void SubscribeAcknowledgeEncodeWritesNothingWhenItDoesNotFit() {
	const std::array<uint8, 3> codes = { 0x00, 0x02, 0x80 };
	const SubscribeAcknowledgePacket packet{ 10U, codes };
	ExpectTooSmallBufferWritesNothing(packet, SubscribeAcknowledgeExampleBytes.size());
}


// ---------------------------------------------------------------------------------------------------------------------
// UNSUBSCRIBE

static void UnsubscribeDecodeRefusesFlagsThatAreNotTwo() {
	const std::vector<uint8> body = UnsubscribeBodyWith("a");
	ExpectUnsubscribeStatus(0x00U, body, ResultStatus::protocolError);
	ExpectUnsubscribeStatus(0x01U, body, ResultStatus::protocolError);
	ExpectUnsubscribeStatus(0x03U, body, ResultStatus::protocolError);
	ExpectUnsubscribeStatus(0x0FU, body, ResultStatus::protocolError);
	ExpectUnsubscribeStatus(UnsubscribeFlags, body, ResultStatus::ok);
}


static void UnsubscribeDecodeRefusesPacketIdentifierZero() {
	std::vector<uint8> body = UnsubscribeBodyWith("a");
	body[0] = 0x00;
	body[1] = 0x00;
	ExpectUnsubscribeStatus(UnsubscribeFlags, body, ResultStatus::protocolError);
}


// MQTT 3.10.3, MQTT-3.10.3-2: at least one Topic Filter.
static void UnsubscribeDecodeRefusesNoFilter() {
	const std::vector<uint8> body = { 0x00, 0x0A };
	ExpectUnsubscribeStatus(UnsubscribeFlags, body, ResultStatus::protocolError);
}


// MQTT 4.7.1 and 4.7.3, the same as SUBSCRIBE.
static void UnsubscribeDecodeRefusesInvalidFilters() {
	ExpectUnsubscribeStatus(UnsubscribeFlags, UnsubscribeBodyWith(""), ResultStatus::protocolError);
	ExpectUnsubscribeStatus(UnsubscribeFlags, UnsubscribeBodyWith("a+"), ResultStatus::protocolError);
	ExpectUnsubscribeStatus(UnsubscribeFlags, UnsubscribeBodyWith("a/#/b"), ResultStatus::protocolError);
	ExpectUnsubscribeStatus(UnsubscribeFlags, UnsubscribeBodyWith("sport#"), ResultStatus::protocolError);
}


// MQTT 3.10.3, MQTT-3.10.3-1 and 1.5.3: a filter is a UTF-8 string with no U+0000.
static void UnsubscribeDecodeRefusesAFilterThatIsNotAValidString() {
	const std::vector<uint8> notUtf8 = { 0x00, 0x0A, 0x00, 0x01, 0xC3 };
	ExpectUnsubscribeStatus(UnsubscribeFlags, notUtf8, ResultStatus::invalidData);

	std::string_view withNull("a\0b", 3U);
	ExpectUnsubscribeStatus(UnsubscribeFlags, UnsubscribeBodyWith(withNull), ResultStatus::invalidData);
}


static void UnsubscribeDecodeRefusesEveryShortBody() {
	const std::span<const uint8> body = BodyOf(UnsubscribeExampleBytes);
	for (std::size_t length = 0U; length < body.size(); length++) {
		std::span<const uint8> cut = body.first(length);
		if (length == 2U) {
			VHAL_CHECK_EQ(StatusOf(UnsubscribePacket::Decode(ProtocolVersion::Version311, UnsubscribeFlags, cut)), ResultStatus::protocolError);
		} else if (length == 7U) {
			// One whole entry: a valid UNSUBSCRIBE with the filter "a/b".
			Result<UnsubscribePacket> shorter = UnsubscribePacket::Decode(ProtocolVersion::Version311, UnsubscribeFlags, cut);
			VHAL_CHECK(shorter.IsOk());
			if (shorter.IsOk()) {
				const std::array<std::string_view, 1> first = { ExampleFilters[0] };
				ExpectSameFilters(TopicFilterList{ first }, shorter.Value().filters);
			}
		} else {
			VHAL_CHECK_EQ(StatusOf(UnsubscribePacket::Decode(ProtocolVersion::Version311, UnsubscribeFlags, cut)), ResultStatus::invalidData);
		}
	}
}


static void UnsubscribeDecodeRefusesATrailingByte() {
	std::vector<uint8> body(BodyOf(UnsubscribeExampleBytes).begin(), BodyOf(UnsubscribeExampleBytes).end());
	body.push_back(0x00);
	ExpectUnsubscribeStatus(UnsubscribeFlags, body, ResultStatus::invalidData);
}


static void UnsubscribeEncodeRefusesInvalidFieldsWithoutWriting() {
	const std::array<std::string_view, 1> one = { "a" };
	const std::array<std::string_view, 1> badFilter = { "a+" };
	const std::array<std::string_view, 1> emptyFilter = { "" };

	// MQTT 2.3.1, MQTT-2.3.1-1: the Packet Identifier is not 0.
	ExpectEncodeRefused(UnsubscribePacket{ 0U, TopicFilterList{ one } }, ResultStatus::invalidData);

	// MQTT 3.10.3, MQTT-3.10.3-2: at least one Topic Filter.
	ExpectEncodeRefused(UnsubscribePacket{ 10U, TopicFilterList{ std::span<const std::string_view>() } }, ResultStatus::invalidData);

	// MQTT 4.7.1 and 4.7.3: a valid Topic Filter.
	ExpectEncodeRefused(UnsubscribePacket{ 10U, TopicFilterList{ badFilter } }, ResultStatus::invalidData);
	ExpectEncodeRefused(UnsubscribePacket{ 10U, TopicFilterList{ emptyFilter } }, ResultStatus::invalidData);
}


static void UnsubscribeEncodeWritesNothingWhenItDoesNotFit() {
	const UnsubscribePacket packet{ 10U, TopicFilterList{ ExampleFilters } };
	ExpectTooSmallBufferWritesNothing(packet, UnsubscribeExampleBytes.size());
}


// ---------------------------------------------------------------------------------------------------------------------
// UNSUBACK

static void UnsubscribeAcknowledgeDecodeRefusesFlagsThatAreNotZero() {
	ExpectUnsubscribeAcknowledgeStatus(0x02U, UnsubscribeAcknowledgeExampleBytes, ResultStatus::protocolError);
	ExpectUnsubscribeAcknowledgeStatus(0x0FU, UnsubscribeAcknowledgeExampleBytes, ResultStatus::protocolError);
}


// MQTT 3.11.1: the Remaining Length of an UNSUBACK is 2, so any other body is malformed.
static void UnsubscribeAcknowledgeDecodeRefusesEveryBodyLengthButTwo() {
	const std::vector<uint8> none;
	const std::vector<uint8> one = { 0x00 };
	const std::vector<uint8> trailing = { 0x00, 0x0A, 0x00 };
	const std::vector<uint8> trailingTwo = { 0x00, 0x0A, 0x00, 0x00 };
	ExpectUnsubscribeAcknowledgeStatus(0U, none, ResultStatus::invalidData);
	ExpectUnsubscribeAcknowledgeStatus(0U, one, ResultStatus::invalidData);
	ExpectUnsubscribeAcknowledgeStatus(0U, trailing, ResultStatus::invalidData);
	ExpectUnsubscribeAcknowledgeStatus(0U, trailingTwo, ResultStatus::invalidData);
}


// MQTT 2.3.1, MQTT-2.3.1-7: the UNSUBACK carries the Packet Identifier of an UNSUBSCRIBE, which is not 0.
static void UnsubscribeAcknowledgeDecodeRefusesPacketIdentifierZero() {
	const std::vector<uint8> body = { 0x00, 0x00 };
	ExpectUnsubscribeAcknowledgeStatus(0U, body, ResultStatus::protocolError);
}


static void UnsubscribeAcknowledgeEncodeRefusesPacketIdentifierZeroWithoutWriting() {
	ExpectEncodeRefused(UnsubscribeAcknowledgePacket{ 0U }, ResultStatus::invalidData);
}


static void UnsubscribeAcknowledgeEncodeWritesNothingWhenItDoesNotFit() {
	ExpectTooSmallBufferWritesNothing(UnsubscribeAcknowledgePacket{ 10U }, UnsubscribeAcknowledgeExampleBytes.size());
}


// ---------------------------------------------------------------------------------------------------------------------
// Version5

// MQTT 5.0 is not yet added, so every Decode, Encode and GetRemainingLength that takes a version refuses Version5.
static void EveryPacketReturnsNotSupportedForVersion5() {
	std::array<uint8, 16> buffer{};
	buffer.fill(Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	const std::span<const uint8> body = BodyOf(SubscribeExampleBytes);

	const SubscribePacket subscribe{ 10U, SubscriptionList{ ExampleSubscriptions } };
	VHAL_CHECK_EQ(StatusOf(subscribe.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(subscribe.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(StatusOf(SubscribePacket::Decode(ProtocolVersion::Version5, SubscribeFlags, body)), ResultStatus::notSupported);

	const std::array<uint8, 1> code = { 0x00 };
	const SubscribeAcknowledgePacket acknowledge{ 10U, code };
	VHAL_CHECK_EQ(StatusOf(acknowledge.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(acknowledge.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(StatusOf(SubscribeAcknowledgePacket::Decode(ProtocolVersion::Version5, 0U, body)), ResultStatus::notSupported);

	const UnsubscribePacket unsubscribe{ 10U, TopicFilterList{ ExampleFilters } };
	VHAL_CHECK_EQ(StatusOf(unsubscribe.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(unsubscribe.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(StatusOf(UnsubscribePacket::Decode(ProtocolVersion::Version5, UnsubscribeFlags, body)), ResultStatus::notSupported);

	const UnsubscribeAcknowledgePacket unsubscribeAcknowledge{ 10U };
	VHAL_CHECK_EQ(StatusOf(unsubscribeAcknowledge.GetRemainingLength(ProtocolVersion::Version5)), ResultStatus::notSupported);
	VHAL_CHECK_EQ(unsubscribeAcknowledge.Encode(ProtocolVersion::Version5, writer), ResultStatus::notSupported);
	VHAL_CHECK_EQ(StatusOf(UnsubscribeAcknowledgePacket::Decode(ProtocolVersion::Version5, 0U, body)), ResultStatus::notSupported);

	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK(IsFilledWith(buffer, Sentinel));
}


int main() {
	EncodesTheSubscribeExampleByteForByte();
	EncodesTheSubscribeAcknowledgeExampleByteForByte();
	EncodesTheUnsubscribeExampleByteForByte();
	EncodesTheUnsubscribeAcknowledgeExampleByteForByte();
	DecodesTheSubscribeExample();
	DecodesTheSubscribeAcknowledgeExample();
	DecodesTheUnsubscribeExample();
	DecodesTheUnsubscribeAcknowledgeExample();
	DecodedFieldsAreViewsIntoTheBody();
	RoundTripsOneSubscriptionOfEachQuality();
	RoundTripsSeveralSubscriptionsAndReencodesThemToTheSameBytes();
	RoundTripsOneAndSeveralUnsubscribeFilters();
	RoundTripsEveryReturnCode();
	ListsReportTheirCount();
	SubscribeDecodeRefusesFlagsThatAreNotTwo();
	SubscribeDecodeRefusesPacketIdentifierZero();
	SubscribeDecodeRefusesNoFilter();
	SubscribeDecodeRefusesReservedBitsOfTheRequestedQuality();
	SubscribeDecodeRefusesQualityThree();
	SubscribeDecodeRefusesInvalidFilters();
	SubscribeDecodeRefusesAFilterThatIsNotAValidString();
	SubscribeDecodeRefusesEveryShortBody();
	SubscribeDecodeRefusesATrailingByte();
	SubscribeEncodeRefusesInvalidFieldsWithoutWriting();
	SubscribeEncodeWritesNothingWhenItDoesNotFit();
	SubscribeAcknowledgeDecodeRefusesFlagsThatAreNotZero();
	SubscribeAcknowledgeDecodeRefusesPacketIdentifierZero();
	SubscribeAcknowledgeDecodeRefusesNoReturnCode();
	SubscribeAcknowledgeDecodeRefusesReservedReturnCodes();
	SubscribeAcknowledgeDecodeReadsEveryCutAsAShorterPacket();
	SubscribeAcknowledgeEncodeRefusesInvalidFieldsWithoutWriting();
	SubscribeAcknowledgeEncodeWritesNothingWhenItDoesNotFit();
	UnsubscribeDecodeRefusesFlagsThatAreNotTwo();
	UnsubscribeDecodeRefusesPacketIdentifierZero();
	UnsubscribeDecodeRefusesNoFilter();
	UnsubscribeDecodeRefusesInvalidFilters();
	UnsubscribeDecodeRefusesAFilterThatIsNotAValidString();
	UnsubscribeDecodeRefusesEveryShortBody();
	UnsubscribeDecodeRefusesATrailingByte();
	UnsubscribeEncodeRefusesInvalidFieldsWithoutWriting();
	UnsubscribeEncodeWritesNothingWhenItDoesNotFit();
	UnsubscribeAcknowledgeDecodeRefusesFlagsThatAreNotZero();
	UnsubscribeAcknowledgeDecodeRefusesEveryBodyLengthButTwo();
	UnsubscribeAcknowledgeDecodeRefusesPacketIdentifierZero();
	UnsubscribeAcknowledgeEncodeRefusesPacketIdentifierZeroWithoutWriting();
	UnsubscribeAcknowledgeEncodeWritesNothingWhenItDoesNotFit();
	EveryPacketReturnsNotSupportedForVersion5();
	return VhalCheck::Finish("TestSubscribePacket");
}
