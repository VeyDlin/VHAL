// The MQTT 5.0 property codec (Version5/Properties.h): the bytes of each data type, encoded and decoded, the Variable Byte Integer at its
// boundaries and the forms that are refused, the validation of a property block (an unknown identifier, an identifier that the packet does
// not allow, a repeat, a Property Length that runs past the body, a truncated value, and a string that is not UTF-8), the lookups and the
// cursors, the User Property view, and the writer's refusals. The expected bytes are written out by hand from the layouts in MQTT 5.0 sections
// 1.5 and 2.2.2, not produced by the code under test.
#include <VhalCheck.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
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
using Mqtt::Reader;
using Mqtt::Writer;
using Mqtt::Version5::PacketBit;
using Mqtt::Version5::PacketSet;
using Mqtt::Version5::PropertyEntry;
using Mqtt::Version5::PropertyIdentifier;
using Mqtt::Version5::PropertyReader;
using Mqtt::Version5::PropertyWriter;
using Mqtt::Version5::StringPair;
using Mqtt::Version5::UserPropertyView;
using Mqtt::Version5::WillPropertiesSet;


static constexpr uint8 Sentinel = 0xEEU;


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// Reads a property block that starts with its Property Length, for the packets of the given bit.
static Result<PropertyReader> ReadBlock(PacketSet packets, const std::vector<uint8>& bytes) {
	Reader reader{ std::span<const uint8>(bytes) };
	return PropertyReader::Read(packets, reader);
}


// Reads a block and checks that the status is the expected one. A block that reads back ok must also consume every byte, which the caller
// checks with the reader when it needs to.
static void ExpectBlockStatus(PacketSet packets, const std::vector<uint8>& bytes, ResultStatus expected) {
	Result<PropertyReader> block = ReadBlock(packets, bytes);
	VHAL_CHECK_EQ(StatusOf(block), expected);
}


// Writes one property with the writer into a buffer of exactly the expected size, and checks the bytes.
template<typename Write>
static void ExpectWritten(Write write, const std::vector<uint8>& expected) {
	std::vector<uint8> buffer(expected.size(), Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	PropertyWriter properties{ writer };
	VHAL_CHECK_EQ(write(properties), ResultStatus::ok);
	VHAL_CHECK_EQ(writer.GetSize(), expected.size());
	VHAL_CHECK(buffer == expected);
}


// The first property of a block with the identifier, read back as a Byte, and the value is checked.
static void ExpectFlagValue(PacketSet packets, const std::vector<uint8>& bytes, PropertyIdentifier identifier, bool expected) {
	Result<PropertyReader> block = ReadBlock(packets, bytes);
	VHAL_CHECK(block.IsOk());
	if (block.IsErr()) {
		return;
	}

	Result<std::optional<bool>> flag = block.Value().FindFlag(identifier);
	VHAL_CHECK(flag.IsOk());
	if (flag.IsErr()) {
		return;
	}

	VHAL_CHECK(flag.Value().has_value());
	VHAL_CHECK(flag.Value().value() == expected);
}


// The User Property entries of a block, in order, as "name=value" pairs. A block that does not read back gives an empty list.
static std::vector<std::string_view> CollectUserProperties(const std::vector<uint8>& bytes, std::vector<std::string_view>& storage) {
	storage.clear();
	Result<PropertyReader> block = ReadBlock(PacketBit(PacketType::Connect), bytes);
	if (block.IsErr()) {
		return storage;
	}

	UserPropertyView view{ block.Value().GetBlock() };
	auto cursor = view.GetCursor();
	PropertyEntry entry;
	while (cursor.Next(entry)) {
		Result<StringPair> pair = entry.AsStringPair();
		if (pair.IsOk()) {
			storage.push_back(pair.Value().name);
			storage.push_back(pair.Value().value);
		}
	}

	return storage;
}


// ---- Encoding each data type, byte for byte ----

static void WritesAByteAsItsIdentifierAndValue() {
	ExpectWritten([](PropertyWriter& properties) { return properties.WriteByte(PropertyIdentifier::PayloadFormatIndicator, 0x01U); },
		{ 0x01U, 0x01U });
}


static void WritesATwoByteIntegerMostSignificantFirst() {
	ExpectWritten([](PropertyWriter& properties) { return properties.WriteTwoByteInteger(PropertyIdentifier::ReceiveMaximum, 0x0102U); },
		{ 0x21U, 0x01U, 0x02U });
}


static void WritesAFourByteIntegerMostSignificantFirst() {
	ExpectWritten([](PropertyWriter& properties) { return properties.WriteFourByteInteger(PropertyIdentifier::SessionExpiryInterval, 0x00010203U); },
		{ 0x11U, 0x00U, 0x01U, 0x02U, 0x03U });
}


// 300 is 0x12C: the low seven bits are 0x2C with the top bit set, then 300 / 128 = 2 (MQTT 5.0 section 1.5.5).
static void WritesAVariableByteIntegerInItsShortestForm() {
	ExpectWritten([](PropertyWriter& properties) { return properties.WriteVariableByteInteger(PropertyIdentifier::SubscriptionIdentifier, 300U); },
		{ 0x0BU, 0xACU, 0x02U });
}


static void WritesAUtf8StringWithItsTwoByteLength() {
	ExpectWritten([](PropertyWriter& properties) { return properties.WriteUtf8String(PropertyIdentifier::ContentType, "text"); },
		{ 0x03U, 0x00U, 0x04U, 't', 'e', 'x', 't' });
}


static void WritesBinaryDataWithItsTwoByteLength() {
	static constexpr std::array<uint8, 2> Data = { 0x0DU, 0x0AU };
	ExpectWritten([](PropertyWriter& properties) { return properties.WriteBinaryData(PropertyIdentifier::CorrelationData, Data); },
		{ 0x09U, 0x00U, 0x02U, 0x0DU, 0x0AU });
}


static void WritesAUserPropertyAsTwoStrings() {
	ExpectWritten([](PropertyWriter& properties) {
		return properties.WriteStringPair(PropertyIdentifier::UserProperty, StringPair{ "a", "bc" });
	}, { 0x26U, 0x00U, 0x01U, 'a', 0x00U, 0x02U, 'b', 'c' });
}


// Each size function gives the number of bytes the matching write takes.
static void SizesMatchTheBytesWritten() {
	VHAL_CHECK_EQ(PropertyWriter::GetByteSize(), 2U);
	VHAL_CHECK_EQ(PropertyWriter::GetTwoByteIntegerSize(), 3U);
	VHAL_CHECK_EQ(PropertyWriter::GetFourByteIntegerSize(), 5U);
	VHAL_CHECK_EQ(PropertyWriter::GetVariableByteIntegerSize(300U), 3U);
	VHAL_CHECK_EQ(PropertyWriter::GetUtf8StringSize("text"), 7U);
	VHAL_CHECK_EQ(PropertyWriter::GetBinaryDataSize(std::span<const uint8>{}), 3U);
	VHAL_CHECK_EQ(PropertyWriter::GetStringPairSize(StringPair{ "a", "bc" }), 8U);
}


// ---- Decoding each data type ----

static void ReadsEveryDataTypeFromItsBytes() {
	// A Will with a Byte, a Four Byte Integer, a string, and binary data.
	std::vector<uint8> willBlock = {
		0x13U,
		0x01U, 0x01U,
		0x18U, 0x00U, 0x00U, 0x00U, 0x0AU,
		0x03U, 0x00U, 0x04U, 't', 'e', 'x', 't',
		0x09U, 0x00U, 0x02U, 0x0DU, 0x0AU
	};
	Result<PropertyReader> will = ReadBlock(WillPropertiesSet, willBlock);
	VHAL_CHECK(will.IsOk());
	if (will.IsOk()) {
		VHAL_CHECK(will.Value().FindByte(PropertyIdentifier::PayloadFormatIndicator).value_or(0U) == 0x01U);
		VHAL_CHECK(will.Value().FindFourByteInteger(PropertyIdentifier::WillDelayInterval).value_or(0U) == 10U);
		VHAL_CHECK(will.Value().FindUtf8String(PropertyIdentifier::ContentType).value_or("") == "text");
		std::optional<std::span<const uint8>> correlation = will.Value().FindBinaryData(PropertyIdentifier::CorrelationData);
		VHAL_CHECK(correlation.has_value());
		if (correlation.has_value()) {
			VHAL_CHECK(correlation->size() == 2U);
			VHAL_CHECK((*correlation)[0] == 0x0DU);
			VHAL_CHECK((*correlation)[1] == 0x0AU);
		}
	}

	// A CONNECT with a Two Byte Integer and a Four Byte Integer.
	std::vector<uint8> connectBlock = { 0x08U, 0x21U, 0x01U, 0x02U, 0x11U, 0x00U, 0x01U, 0x02U, 0x03U };
	Result<PropertyReader> connect = ReadBlock(PacketBit(PacketType::Connect), connectBlock);
	VHAL_CHECK(connect.IsOk());
	if (connect.IsOk()) {
		VHAL_CHECK(connect.Value().FindTwoByteInteger(PropertyIdentifier::ReceiveMaximum).value_or(0U) == 0x0102U);
		VHAL_CHECK(connect.Value().FindFourByteInteger(PropertyIdentifier::SessionExpiryInterval).value_or(0U) == 0x00010203U);
	}
}


// The variable byte integer at the end of each length, in the form that the encoder writes and the decoder reads (MQTT 5.0 section 1.5.5).
// The property is Subscription Identifier, which PUBLISH carries, and each value is written out by hand.
struct VariableByteCase {
	uint32 value;
	std::vector<uint8> property;
};


static void VariableByteIntegerBoundaries() {
	const std::vector<VariableByteCase> cases = {
		{ 1U, { 0x02U, 0x0BU, 0x01U } },
		{ 127U, { 0x02U, 0x0BU, 0x7FU } },
		{ 128U, { 0x03U, 0x0BU, 0x80U, 0x01U } },
		{ 16383U, { 0x03U, 0x0BU, 0xFFU, 0x7FU } },
		{ 16384U, { 0x04U, 0x0BU, 0x80U, 0x80U, 0x01U } },
		{ 2097151U, { 0x04U, 0x0BU, 0xFFU, 0xFFU, 0x7FU } },
		{ 2097152U, { 0x05U, 0x0BU, 0x80U, 0x80U, 0x80U, 0x01U } },
		{ 268435455U, { 0x05U, 0x0BU, 0xFFU, 0xFFU, 0xFFU, 0x7FU } }
	};
	for (const VariableByteCase& testCase : cases) {
		Result<PropertyReader> block = ReadBlock(PacketBit(PacketType::Publish), testCase.property);
		VHAL_CHECK(block.IsOk());
		if (block.IsErr()) {
			continue;
		}

		std::optional<PropertyEntry> entry = block.Value().Find(PropertyIdentifier::SubscriptionIdentifier);
		VHAL_CHECK(entry.has_value());
		if (entry.has_value()) {
			Result<uint32> decoded = entry->AsVariableByteInteger();
			VHAL_CHECK(decoded.IsOk());
			if (decoded.IsOk()) {
				VHAL_CHECK_EQ(decoded.Value(), testCase.value);
			}
		}

		// The case holds its Property Length first, which the block read needs; the writer writes the property alone.
		std::vector<uint8> property(testCase.property.begin() + 1, testCase.property.end());
		ExpectWritten([&testCase](PropertyWriter& properties) {
			return properties.WriteVariableByteInteger(PropertyIdentifier::SubscriptionIdentifier, testCase.value);
		}, property);
	}
}


static void RefusesAVariableByteIntegerOfFiveBytes() {
	ExpectBlockStatus(PacketBit(PacketType::Publish), { 0x06U, 0x0BU, 0x80U, 0x80U, 0x80U, 0x80U, 0x01U }, ResultStatus::invalidData);
}


static void RefusesAVariableByteIntegerThatIsNotInItsShortestForm() {
	// 1 in two bytes, and 127 in three bytes: both are longer than their value needs (MQTT 5.0 section 1.5.5, MQTT-1.5.5-1).
	ExpectBlockStatus(PacketBit(PacketType::Publish), { 0x03U, 0x0BU, 0x81U, 0x00U }, ResultStatus::invalidData);
	ExpectBlockStatus(PacketBit(PacketType::Publish), { 0x04U, 0x0BU, 0xFFU, 0x80U, 0x00U }, ResultStatus::invalidData);
}


static void RefusesAPropertyLengthThatIsNotInItsShortestForm() {
	// The Property Length of 0 in two bytes, and a Property Length of five bytes (MQTT 5.0 section 2.2.2.1).
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x80U, 0x00U }, ResultStatus::invalidData);
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x80U, 0x80U, 0x80U, 0x80U, 0x01U }, ResultStatus::invalidData);
}


static void ReadsAnEmptyBlock() {
	std::vector<uint8> bytes = { 0x00U };
	Result<PropertyReader> block = ReadBlock(PacketBit(PacketType::Connect), bytes);
	VHAL_CHECK(block.IsOk());
	if (block.IsOk()) {
		PropertyEntry entry;
		auto cursor = block.Value().GetCursor();
		VHAL_CHECK(cursor.Next(entry) == false);
		VHAL_CHECK(block.Value().Find(PropertyIdentifier::ReasonString).has_value() == false);
		VHAL_CHECK(block.Value().GetBlock().empty());
	}
}


// ---- Validation of a block ----

static void RefusesAnUnknownIdentifier() {
	// 0x30 is not an identifier of MQTT 5.0, and a first byte with the top bit set is not one either (MQTT 5.0 section 2.2.2.2).
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x01U, 0x30U }, ResultStatus::invalidData);
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x02U, 0x80U, 0x00U }, ResultStatus::invalidData);
}


static void RefusesAnIdentifierThatThePacketDoesNotAllow() {
	// Receive Maximum is in CONNECT and CONNACK only, so a PUBLISH that carries it is a Malformed Packet.
	ExpectBlockStatus(PacketBit(PacketType::Publish), { 0x03U, 0x21U, 0x00U, 0x01U }, ResultStatus::invalidData);
	// Session Expiry Interval is not a Will Property.
	ExpectBlockStatus(WillPropertiesSet, { 0x05U, 0x11U, 0x00U, 0x00U, 0x00U, 0x01U }, ResultStatus::invalidData);
	// A User Property is allowed in every packet, so it reads in a Will.
	ExpectBlockStatus(WillPropertiesSet, { 0x07U, 0x26U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, 'b' }, ResultStatus::ok);
}


static void RefusesARepeatedPropertyAsAProtocolError() {
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x06U, 0x21U, 0x00U, 0x01U, 0x21U, 0x00U, 0x02U }, ResultStatus::protocolError);
	// A Subscription Identifier may not repeat in SUBSCRIBE (MQTT 5.0 section 3.8.2.1.2).
	ExpectBlockStatus(PacketBit(PacketType::Subscribe), { 0x04U, 0x0BU, 0x01U, 0x0BU, 0x02U }, ResultStatus::protocolError);
}


static void AcceptsRepeatedUserPropertiesAndIteratesThemInOrder() {
	// User Property "a"="1", then a Receive Maximum of 5, then User Property "b"="2". The cursor of the User Properties skips the Receive
	// Maximum (MQTT 5.0 section 3.1.2.11.8).
	std::vector<uint8> block = {
		0x11U,
		0x26U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, '1',
		0x21U, 0x00U, 0x05U,
		0x26U, 0x00U, 0x01U, 'b', 0x00U, 0x01U, '2'
	};
	std::vector<std::string_view> storage;
	std::vector<std::string_view> pairs = CollectUserProperties(block, storage);
	VHAL_CHECK_EQ(pairs.size(), 4U);
	if (pairs.size() == 4U) {
		VHAL_CHECK_EQ(pairs[0], "a");
		VHAL_CHECK_EQ(pairs[1], "1");
		VHAL_CHECK_EQ(pairs[2], "b");
		VHAL_CHECK_EQ(pairs[3], "2");
	}

	Result<PropertyReader> reader = ReadBlock(PacketBit(PacketType::Connect), block);
	VHAL_CHECK(reader.IsOk());
	if (reader.IsOk()) {
		VHAL_CHECK(reader.Value().FindTwoByteInteger(PropertyIdentifier::ReceiveMaximum).value_or(0U) == 5U);
	}
}


static void AcceptsRepeatedSubscriptionIdentifiersInPublish() {
	// A PUBLISH carries one Subscription Identifier for each subscription that matched it (MQTT 5.0 section 3.3.2.3.8).
	std::vector<uint8> block = { 0x04U, 0x0BU, 0x01U, 0x0BU, 0x02U };
	Result<PropertyReader> reader = ReadBlock(PacketBit(PacketType::Publish), block);
	VHAL_CHECK(reader.IsOk());
	if (reader.IsOk()) {
		PropertyEntry entry;
		auto cursor = reader.Value().GetCursor(PropertyIdentifier::SubscriptionIdentifier);
		VHAL_CHECK(cursor.Next(entry));
		VHAL_CHECK_EQ(entry.AsVariableByteInteger().ValueOr(0U), 1U);
		VHAL_CHECK(cursor.Next(entry));
		VHAL_CHECK_EQ(entry.AsVariableByteInteger().ValueOr(0U), 2U);
		VHAL_CHECK(cursor.Next(entry) == false);
	}
}


static void RefusesASubscriptionIdentifierOfZero() {
	// The Subscription Identifier is 1 to 268,435,455, and 0 is a Protocol Error (MQTT 5.0 section 3.3.2.3.8).
	ExpectBlockStatus(PacketBit(PacketType::Publish), { 0x02U, 0x0BU, 0x00U }, ResultStatus::protocolError);
}


static void RefusesAPropertyLengthLongerThanTheBody() {
	// The Property Length says five bytes and three follow.
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x05U, 0x21U, 0x00U }, ResultStatus::invalidData);
}


static void RefusesAValueCutShortByTheBlock() {
	// The block holds two bytes, the identifier and one byte of a two-byte value.
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x02U, 0x21U, 0x00U }, ResultStatus::invalidData);
	// A four-byte value cut to one byte in its block.
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x02U, 0x11U, 0x00U }, ResultStatus::invalidData);
}


static void RefusesAStringThatIsNotUtf8OrHasANullCharacter() {
	// An overlong encoding of U+0000 (0xC0 0x80) is not well-formed UTF-8 (MQTT 5.0 section 1.5.4).
	ExpectBlockStatus(WillPropertiesSet, { 0x05U, 0x03U, 0x00U, 0x02U, 0xC0U, 0x80U }, ResultStatus::invalidData);
	// U+0000 itself is a Malformed Packet (MQTT-1.5.4-2).
	ExpectBlockStatus(WillPropertiesSet, { 0x05U, 0x03U, 0x00U, 0x02U, 'a', 0x00U }, ResultStatus::invalidData);
	// 0xFF never appears in UTF-8.
	ExpectBlockStatus(WillPropertiesSet, { 0x04U, 0x03U, 0x00U, 0x01U, 0xFFU }, ResultStatus::invalidData);
	// A User Property with an invalid name is refused too, as a string pair.
	ExpectBlockStatus(PacketBit(PacketType::Connect), { 0x05U, 0x26U, 0x00U, 0x01U, 0xC0U, 0x80U }, ResultStatus::invalidData);
}


static void FlagPropertiesAcceptZeroAndOneAndRefuseOtherValues() {
	// Request Problem Information of 0 and 1 (MQTT 5.0 section 3.1.2.11.7); 2 is a Protocol Error.
	ExpectFlagValue(PacketBit(PacketType::Connect), { 0x02U, 0x17U, 0x01U }, PropertyIdentifier::RequestProblemInformation, true);
	ExpectFlagValue(PacketBit(PacketType::Connect), { 0x02U, 0x17U, 0x00U }, PropertyIdentifier::RequestProblemInformation, false);

	std::vector<uint8> bytes = { 0x02U, 0x17U, 0x02U };
	Result<PropertyReader> block = ReadBlock(PacketBit(PacketType::Connect), bytes);
	VHAL_CHECK(block.IsOk());
	if (block.IsOk()) {
		Result<std::optional<bool>> flag = block.Value().FindFlag(PropertyIdentifier::RequestProblemInformation);
		VHAL_CHECK_EQ(StatusOf(flag), ResultStatus::protocolError);
	}
}


// ---- Lookups ----

static void FindsTheFirstPropertyWithAnIdentifierAndNothingWhenAbsent() {
	std::vector<uint8> bytes = { 0x06U, 0x21U, 0x00U, 0x01U, 0x22U, 0x00U, 0x00U };
	Result<PropertyReader> block = ReadBlock(PacketBit(PacketType::Connect), bytes);
	VHAL_CHECK(block.IsOk());
	if (block.IsOk()) {
		VHAL_CHECK(block.Value().FindTwoByteInteger(PropertyIdentifier::ReceiveMaximum).value_or(0U) == 1U);
		VHAL_CHECK(block.Value().FindTwoByteInteger(PropertyIdentifier::TopicAliasMaximum).value_or(9U) == 0U);
		VHAL_CHECK(block.Value().FindFourByteInteger(PropertyIdentifier::MaximumPacketSize).has_value() == false);
		VHAL_CHECK(block.Value().FindUtf8String(PropertyIdentifier::ReasonString).has_value() == false);
	}
}


static void ReadStopsAtItsBlockAndLeavesTheRest() {
	// The block is the first three bytes, and the reader stands at the byte after it.
	std::vector<uint8> bytes = { 0x02U, 0x17U, 0x01U, 0xAAU };
	Reader reader{ std::span<const uint8>(bytes) };
	Result<PropertyReader> block = PropertyReader::Read(PacketBit(PacketType::Connect), reader);
	VHAL_CHECK(block.IsOk());
	VHAL_CHECK_EQ(reader.GetRemaining(), 1U);
}


// ---- The User Property view ----

static void CreatesAUserPropertyViewOnlyFromUserPropertyEntries() {
	std::vector<uint8> entries = { 0x26U, 0x00U, 0x01U, 'a', 0x00U, 0x01U, '1' };
	Result<UserPropertyView> view = UserPropertyView::Create(std::span<const uint8>(entries));
	VHAL_CHECK(view.IsOk());
	if (view.IsOk()) {
		PropertyEntry entry;
		auto cursor = view.Value().GetCursor();
		VHAL_CHECK(cursor.Next(entry));
		VHAL_CHECK(cursor.Next(entry) == false);
		VHAL_CHECK_EQ(view.Value().GetSize(), 7U);
	}

	std::vector<uint8> reasonString = { 0x1FU, 0x00U, 0x01U, 'a' };
	VHAL_CHECK_EQ(StatusOf(UserPropertyView::Create(std::span<const uint8>(reasonString))), ResultStatus::invalidData);
	std::vector<uint8> truncated = { 0x26U, 0x00U, 0x05U, 'a' };
	VHAL_CHECK_EQ(StatusOf(UserPropertyView::Create(std::span<const uint8>(truncated))), ResultStatus::invalidData);

	Result<UserPropertyView> empty = UserPropertyView::Create(std::span<const uint8>{});
	VHAL_CHECK(empty.IsOk());
	if (empty.IsOk()) {
		VHAL_CHECK_EQ(empty.Value().GetSize(), 0U);
	}
}


// ---- The writer's refusals ----

static void WriterWritesNothingWhenAPropertyDoesNotFit() {
	std::vector<uint8> buffer(3, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	PropertyWriter properties{ writer };
	VHAL_CHECK_EQ(properties.WriteFourByteInteger(PropertyIdentifier::SessionExpiryInterval, 1U), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
	VHAL_CHECK_EQ(properties.WriteUtf8String(PropertyIdentifier::ContentType, "abc"), ResultStatus::bufferOverflow);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
}


static void WriterRefusesInvalidValuesWithoutWriting() {
	std::vector<uint8> buffer(32, Sentinel);
	Writer writer{ std::span<uint8>(buffer) };
	PropertyWriter properties{ writer };
	VHAL_CHECK_EQ(properties.WriteVariableByteInteger(PropertyIdentifier::SubscriptionIdentifier, 268435456U), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(properties.WriteUtf8String(PropertyIdentifier::ContentType, std::string_view("a\0b", 3)), ResultStatus::invalidData);
	VHAL_CHECK_EQ(properties.WriteStringPair(PropertyIdentifier::UserProperty, StringPair{ "ok", "\xFF" }), ResultStatus::invalidData);
	VHAL_CHECK_EQ(writer.GetSize(), 0U);
}


int main() {
	WritesAByteAsItsIdentifierAndValue();
	WritesATwoByteIntegerMostSignificantFirst();
	WritesAFourByteIntegerMostSignificantFirst();
	WritesAVariableByteIntegerInItsShortestForm();
	WritesAUtf8StringWithItsTwoByteLength();
	WritesBinaryDataWithItsTwoByteLength();
	WritesAUserPropertyAsTwoStrings();
	SizesMatchTheBytesWritten();
	ReadsEveryDataTypeFromItsBytes();
	VariableByteIntegerBoundaries();
	RefusesAVariableByteIntegerOfFiveBytes();
	RefusesAVariableByteIntegerThatIsNotInItsShortestForm();
	RefusesAPropertyLengthThatIsNotInItsShortestForm();
	ReadsAnEmptyBlock();
	RefusesAnUnknownIdentifier();
	RefusesAnIdentifierThatThePacketDoesNotAllow();
	RefusesARepeatedPropertyAsAProtocolError();
	AcceptsRepeatedUserPropertiesAndIteratesThemInOrder();
	AcceptsRepeatedSubscriptionIdentifiersInPublish();
	RefusesASubscriptionIdentifierOfZero();
	RefusesAPropertyLengthLongerThanTheBody();
	RefusesAValueCutShortByTheBlock();
	RefusesAStringThatIsNotUtf8OrHasANullCharacter();
	FlagPropertiesAcceptZeroAndOneAndRefuseOtherValues();
	FindsTheFirstPropertyWithAnIdentifierAndNothingWhenAbsent();
	ReadStopsAtItsBlockAndLeavesTheRest();
	CreatesAUserPropertyViewOnlyFromUserPropertyEntries();
	WriterWritesNothingWhenAPropertyDoesNotFit();
	WriterRefusesInvalidValuesWithoutWriting();
	return VhalCheck::Finish("TestVersion5Properties");
}
