#pragma once
// The properties of MQTT 5.0 (section 2.2.2): the identifiers and their data types (Table 2-4), the packets and the Will Properties that each
// identifier may appear in, the reader that checks a property block once and then gives its properties as views, the writer that puts the
// properties of a packet into a Writer, and UserPropertyView, the User Properties of a packet. A property block is the Property Length and
// the properties after it. The bytes of a block are views into the caller's buffer, as the packet fields are (Packet.h). The table lists
// every packet type of section 2.2.2.2, so the packets that part 1b adds need only their decoders.
//
// The errors follow section 4.13. An identifier that is unknown or not allowed in the packet, a value that does not fit its data type, a
// string that is not well-formed UTF-8 or that holds U+0000, a Variable Byte Integer that is not in its shortest form, and a Property Length
// that runs past the body are Malformed Packets, which Read returns as invalidData (MQTT 5.0 sections 1.5.4, 1.5.5, 2.2.2.1, 2.2.2.2). A
// property that repeats where it may not, and a Subscription Identifier of 0, are Protocol Errors, which Read returns as protocolError (MQTT
// 5.0 sections 2.2.2.2, 3.3.2.3.8). The value rules of each packet, such as a Receive Maximum of 0, are in ConnectPackets.h.
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt::Version5 {


// The identifiers of the MQTT 5.0 properties (section 2.2.2.2, Table 2-4). Each one is a single byte in this version, as the note under
// the table says.
enum class PropertyIdentifier : uint8 {
	PayloadFormatIndicator = 0x01,
	MessageExpiryInterval = 0x02,
	ContentType = 0x03,
	ResponseTopic = 0x08,
	CorrelationData = 0x09,
	SubscriptionIdentifier = 0x0B,
	SessionExpiryInterval = 0x11,
	AssignedClientIdentifier = 0x12,
	ServerKeepAlive = 0x13,
	AuthenticationMethod = 0x15,
	AuthenticationData = 0x16,
	RequestProblemInformation = 0x17,
	WillDelayInterval = 0x18,
	RequestResponseInformation = 0x19,
	ResponseInformation = 0x1A,
	ServerReference = 0x1C,
	ReasonString = 0x1F,
	ReceiveMaximum = 0x21,
	TopicAliasMaximum = 0x22,
	TopicAlias = 0x23,
	MaximumQualityOfService = 0x24,
	RetainAvailable = 0x25,
	UserProperty = 0x26,
	MaximumPacketSize = 0x27,
	WildcardSubscriptionAvailable = 0x28,
	SubscriptionIdentifierAvailable = 0x29,
	SharedSubscriptionAvailable = 0x2A
};

// The identifiers fit the 64 bits of the duplicate check of PropertyReader::Read.
static_assert(static_cast<uint8>(PropertyIdentifier::SharedSubscriptionAvailable) < 64U);


// The data types of the values (section 2.2.2.2 and section 1.5).
enum class PropertyDataType : uint8 {
	Byte,
	TwoByteInteger,
	FourByteInteger,
	VariableByteInteger,
	Utf8String,
	Utf8StringPair,
	BinaryData
};


// A UTF-8 String Pair, the name and the value of a User Property (MQTT 5.0 section 1.5.7). Both are views into the packet.
struct StringPair {
	std::string_view name;
	std::string_view value;
};


// One row of the identifier table: the identifier, its data type, the packets (and the Will Properties) in which it may appear, and the
// packets in which it may appear more than once. A packet that is not in repeatablePackets may hold the identifier only once.
struct PropertyDefinition {
	PropertyIdentifier identifier;
	PropertyDataType dataType;
	PacketSet packets;
	PacketSet repeatablePackets;
};


// The identifier table of section 2.2.2.2, Table 2-4, with the packets of its Packet / Will Properties column. The repeatable column is the
// rule of each identifier: a User Property may repeat in every packet (section 3.1.2.11.8), and a Subscription Identifier may repeat only in
// a PUBLISH, which carries one for each subscription that matched it (section 3.3.2.3.8).
inline constexpr std::array PropertyDefinitionTable = {
	PropertyDefinition{
		PropertyIdentifier::PayloadFormatIndicator,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::Publish) | WillPropertiesSet,
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::MessageExpiryInterval,
		PropertyDataType::FourByteInteger,
		PacketSetOf(PacketType::Publish) | WillPropertiesSet,
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::ContentType,
		PropertyDataType::Utf8String,
		PacketSetOf(PacketType::Publish) | WillPropertiesSet,
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::ResponseTopic,
		PropertyDataType::Utf8String,
		PacketSetOf(PacketType::Publish) | WillPropertiesSet,
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::CorrelationData,
		PropertyDataType::BinaryData,
		PacketSetOf(PacketType::Publish) | WillPropertiesSet,
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::SubscriptionIdentifier,
		PropertyDataType::VariableByteInteger,
		PacketSetOf(PacketType::Publish, PacketType::Subscribe),
		PacketSetOf(PacketType::Publish)
	},
	PropertyDefinition{
		PropertyIdentifier::SessionExpiryInterval,
		PropertyDataType::FourByteInteger,
		PacketSetOf(PacketType::Connect, PacketType::ConnectAcknowledge, PacketType::Disconnect),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::AssignedClientIdentifier,
		PropertyDataType::Utf8String,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::ServerKeepAlive,
		PropertyDataType::TwoByteInteger,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::AuthenticationMethod,
		PropertyDataType::Utf8String,
		PacketSetOf(PacketType::Connect, PacketType::ConnectAcknowledge, PacketType::Authenticate),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::AuthenticationData,
		PropertyDataType::BinaryData,
		PacketSetOf(PacketType::Connect, PacketType::ConnectAcknowledge, PacketType::Authenticate),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::RequestProblemInformation,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::Connect),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::WillDelayInterval,
		PropertyDataType::FourByteInteger,
		WillPropertiesSet,
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::RequestResponseInformation,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::Connect),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::ResponseInformation,
		PropertyDataType::Utf8String,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::ServerReference,
		PropertyDataType::Utf8String,
		PacketSetOf(PacketType::ConnectAcknowledge, PacketType::Disconnect),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::ReasonString,
		PropertyDataType::Utf8String,
		PacketSetOf(
			PacketType::ConnectAcknowledge,
			PacketType::PublishAcknowledge,
			PacketType::PublishReceived,
			PacketType::PublishRelease,
			PacketType::PublishComplete,
			PacketType::SubscribeAcknowledge,
			PacketType::UnsubscribeAcknowledge,
			PacketType::Disconnect,
			PacketType::Authenticate),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::ReceiveMaximum,
		PropertyDataType::TwoByteInteger,
		PacketSetOf(PacketType::Connect, PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::TopicAliasMaximum,
		PropertyDataType::TwoByteInteger,
		PacketSetOf(PacketType::Connect, PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::TopicAlias,
		PropertyDataType::TwoByteInteger,
		PacketSetOf(PacketType::Publish),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::MaximumQualityOfService,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::RetainAvailable,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::UserProperty,
		PropertyDataType::Utf8StringPair,
		AnyPacketSet,
		AnyPacketSet
	},
	PropertyDefinition{
		PropertyIdentifier::MaximumPacketSize,
		PropertyDataType::FourByteInteger,
		PacketSetOf(PacketType::Connect, PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::WildcardSubscriptionAvailable,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::SubscriptionIdentifierAvailable,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	},
	PropertyDefinition{
		PropertyIdentifier::SharedSubscriptionAvailable,
		PropertyDataType::Byte,
		PacketSetOf(PacketType::ConnectAcknowledge),
		0U
	}
};


// The row of an identifier, or nothing when the byte is not an identifier of MQTT 5.0.
constexpr std::optional<PropertyDefinition> FindPropertyDefinition(uint8 identifier) {
	for (const PropertyDefinition& definition : PropertyDefinitionTable) {
		if (static_cast<uint8>(definition.identifier) == identifier) {
			return definition;
		}
	}

	return std::nullopt;
}


// One property of a block: its identifier, and the bytes of its value as they are in the packet (a string keeps its two-byte length, and a
// Variable Byte Integer keeps its encoding). The As methods read the value with the data type of the identifier. A value that the block has
// already been checked for always reads back.
struct PropertyEntry {
	PropertyIdentifier identifier = PropertyIdentifier::PayloadFormatIndicator;
	std::span<const uint8> value;


	Result<uint8> AsByte() const {
		Reader reader{ value };
		return reader.ReadByte();
	}


	Result<uint16> AsTwoByteInteger() const {
		Reader reader{ value };
		return reader.ReadTwoByteInteger();
	}


	Result<uint32> AsFourByteInteger() const {
		Reader reader{ value };
		return reader.ReadFourByteInteger();
	}


	Result<uint32> AsVariableByteInteger() const {
		Reader reader{ value };
		return reader.ReadVariableByteInteger();
	}


	Result<std::string_view> AsUtf8String() const {
		Reader reader{ value };
		return reader.ReadString();
	}


	Result<std::span<const uint8>> AsBinaryData() const {
		Reader reader{ value };
		return reader.ReadBinary();
	}


	Result<StringPair> AsStringPair() const {
		Reader reader{ value };
		Result<std::string_view> name = reader.ReadString();
		if (name.IsErr()) {
			return ResultStatus::invalidData;
		}

		Result<std::string_view> text = reader.ReadString();
		if (text.IsErr()) {
			return ResultStatus::invalidData;
		}

		return StringPair{ name.Value(), text.Value() };
	}
};


// Reads a Variable Byte Integer in its shortest form (MQTT 5.0 section 1.5.5, MQTT-1.5.5-1). A longer form, or one that runs past the end of the
// bytes, returns invalidData: both are Malformed Packets.
inline Result<uint32> ReadMinimalVariableByteInteger(Reader& reader) {
	std::size_t remainingBefore = reader.GetRemaining();
	Result<uint32> value = reader.ReadVariableByteInteger();
	if (value.IsErr()) {
		return ResultStatus::invalidData;
	}

	std::size_t consumed = remainingBefore - reader.GetRemaining();
	if (consumed != Writer::GetVariableByteSize(value.Value())) {
		return ResultStatus::invalidData;
	}

	return value.Value();
}


// The number of bytes that the value of one data type takes at the start of bytes. A value that does not fit, or a string that is not valid
// UTF-8 (MQTT 5.0 section 1.5.4), returns invalidData.
inline Result<std::size_t> MeasurePropertyValue(PropertyDataType dataType, std::span<const uint8> bytes) {
	Reader reader{ bytes };
	if (dataType == PropertyDataType::Byte) {
		if (reader.ReadByte().IsErr()) {
			return ResultStatus::invalidData;
		}
	} else if (dataType == PropertyDataType::TwoByteInteger) {
		if (reader.ReadTwoByteInteger().IsErr()) {
			return ResultStatus::invalidData;
		}
	} else if (dataType == PropertyDataType::FourByteInteger) {
		if (reader.ReadFourByteInteger().IsErr()) {
			return ResultStatus::invalidData;
		}
	} else if (dataType == PropertyDataType::VariableByteInteger) {
		if (ReadMinimalVariableByteInteger(reader).IsErr()) {
			return ResultStatus::invalidData;
		}
	} else if (dataType == PropertyDataType::Utf8String) {
		if (reader.ReadString().IsErr()) {
			return ResultStatus::invalidData;
		}
	} else if (dataType == PropertyDataType::Utf8StringPair) {
		if (reader.ReadString().IsErr()) {
			return ResultStatus::invalidData;
		}

		if (reader.ReadString().IsErr()) {
			return ResultStatus::invalidData;
		}
	} else {
		if (reader.ReadBinary().IsErr()) {
			return ResultStatus::invalidData;
		}
	}

	return bytes.size() - reader.GetRemaining();
}


// Reads the property at the start of bytes: its identifier, which must be one of MQTT 5.0, and its value. It returns the number of bytes that
// the property takes. The identifier is one byte in this version, so a first byte with its top bit set is not an identifier.
inline Result<std::size_t> ReadPropertyEntry(std::span<const uint8> bytes, PropertyEntry& entry) {
	if (bytes.empty()) {
		return ResultStatus::invalidData;
	}

	std::optional<PropertyDefinition> definition = FindPropertyDefinition(bytes[0]);
	if (!definition.has_value()) {
		return ResultStatus::invalidData;
	}

	Result<std::size_t> valueSize = MeasurePropertyValue(definition->dataType, bytes.subspan(1));
	if (valueSize.IsErr()) {
		return ResultStatus::invalidData;
	}

	entry.identifier = definition->identifier;
	entry.value = bytes.subspan(1, valueSize.Value());
	return std::size_t{ 1U } + valueSize.Value();
}


// Walks the properties of a block that has been checked, in their order. With an identifier, it returns only the properties with that
// identifier. Next returns false at the end of the block.
class PropertyCursor {
	std::span<const uint8> block;
	std::optional<PropertyIdentifier> onlyIdentifier;
	std::size_t position = 0;


public:
	PropertyCursor(std::span<const uint8> checkedBlock, std::optional<PropertyIdentifier> identifierFilter)
		: block(checkedBlock), onlyIdentifier(identifierFilter) {
	}


	bool Next(PropertyEntry& entry) {
		while (position < block.size()) {
			PropertyEntry candidate;
			Result<std::size_t> consumed = ReadPropertyEntry(block.subspan(position), candidate);
			if (consumed.IsErr()) {
				return false;
			}

			position += consumed.Value();
			if (!onlyIdentifier.has_value() || *onlyIdentifier == candidate.identifier) {
				entry = candidate;
				return true;
			}
		}

		return false;
	}
};


// The properties of a packet's property block, checked once by Read. The reader keeps the bytes of the block, and its lookups and cursors
// read them without copies. A lookup that returns a value never fails here: Read has checked that the value fits its data type.
class PropertyReader {
	std::span<const uint8> block;


public:
	// Reads the Property Length and the properties after it from the reader of a packet. packets is the bit of the packet type (PacketBit), or
	// WillPropertiesSet for the Will Properties of CONNECT. Each identifier must be one of MQTT 5.0 and allowed in packets, and each value must
	// fit its data type (invalidData otherwise). A property that repeats where it may not is a Protocol Error (protocolError), and so is a
	// Subscription Identifier of 0. On success the reader has moved past the block.
	static Result<PropertyReader> Read(PacketSet packets, Reader& reader) {
		Result<uint32> propertyLength = ReadMinimalVariableByteInteger(reader);
		if (propertyLength.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (reader.GetRemaining() < propertyLength.Value()) {
			return ResultStatus::invalidData;
		}

		Result<std::span<const uint8>> bytes = reader.ReadBytes(propertyLength.Value());
		if (bytes.IsErr()) {
			return ResultStatus::invalidData;
		}

		std::span<const uint8> block = bytes.Value();
		uint64 seenIdentifiers = 0U;
		std::size_t position = 0;
		while (position < block.size()) {
			PropertyEntry entry;
			Result<std::size_t> consumed = ReadPropertyEntry(block.subspan(position), entry);
			if (consumed.IsErr()) {
				return ResultStatus::invalidData;
			}

			std::optional<PropertyDefinition> definition = FindPropertyDefinition(static_cast<uint8>(entry.identifier));
			if (!definition.has_value()) {
				return ResultStatus::invalidData;
			}

			if ((definition->packets & packets) == 0U) {
				return ResultStatus::invalidData;
			}

			uint64 identifierBit = static_cast<uint64>(1U) << static_cast<uint8>(entry.identifier);
			if ((seenIdentifiers & identifierBit) != 0U && (definition->repeatablePackets & packets) == 0U) {
				return ResultStatus::protocolError;
			}

			seenIdentifiers |= identifierBit;
			if (entry.identifier == PropertyIdentifier::SubscriptionIdentifier) {
				Result<uint32> subscriptionIdentifier = entry.AsVariableByteInteger();
				if (subscriptionIdentifier.IsErr()) {
					return ResultStatus::invalidData;
				}

				if (subscriptionIdentifier.Value() == 0U) {
					return ResultStatus::protocolError;
				}
			}

			position += consumed.Value();
		}

		return PropertyReader(block);
	}


	// The bytes of the block, without the Property Length.
	std::span<const uint8> GetBlock() const {
		return block;
	}


	// A cursor over every property of the block, in order.
	PropertyCursor GetCursor() const {
		return PropertyCursor(block, std::nullopt);
	}


	// A cursor over the properties with the identifier.
	PropertyCursor GetCursor(PropertyIdentifier identifier) const {
		return PropertyCursor(block, identifier);
	}


	// The first property with the identifier, or nothing when the block has none.
	std::optional<PropertyEntry> Find(PropertyIdentifier identifier) const {
		PropertyCursor cursor = GetCursor(identifier);
		PropertyEntry entry;
		if (cursor.Next(entry)) {
			return entry;
		}

		return std::nullopt;
	}


	std::optional<uint8> FindByte(PropertyIdentifier identifier) const {
		std::optional<PropertyEntry> entry = Find(identifier);
		if (!entry.has_value()) {
			return std::nullopt;
		}

		Result<uint8> value = entry->AsByte();
		if (value.IsErr()) {
			return std::nullopt;
		}

		return value.Value();
	}


	std::optional<uint16> FindTwoByteInteger(PropertyIdentifier identifier) const {
		std::optional<PropertyEntry> entry = Find(identifier);
		if (!entry.has_value()) {
			return std::nullopt;
		}

		Result<uint16> value = entry->AsTwoByteInteger();
		if (value.IsErr()) {
			return std::nullopt;
		}

		return value.Value();
	}


	std::optional<uint32> FindFourByteInteger(PropertyIdentifier identifier) const {
		std::optional<PropertyEntry> entry = Find(identifier);
		if (!entry.has_value()) {
			return std::nullopt;
		}

		Result<uint32> value = entry->AsFourByteInteger();
		if (value.IsErr()) {
			return std::nullopt;
		}

		return value.Value();
	}


	std::optional<std::string_view> FindUtf8String(PropertyIdentifier identifier) const {
		std::optional<PropertyEntry> entry = Find(identifier);
		if (!entry.has_value()) {
			return std::nullopt;
		}

		Result<std::string_view> value = entry->AsUtf8String();
		if (value.IsErr()) {
			return std::nullopt;
		}

		return value.Value();
	}


	std::optional<std::span<const uint8>> FindBinaryData(PropertyIdentifier identifier) const {
		std::optional<PropertyEntry> entry = Find(identifier);
		if (!entry.has_value()) {
			return std::nullopt;
		}

		Result<std::span<const uint8>> value = entry->AsBinaryData();
		if (value.IsErr()) {
			return std::nullopt;
		}

		return value.Value();
	}


	// A Byte whose value is 0 or 1, read as a flag. Any other value returns protocolError. The spec states that rule for the Request Response
	// Information and the Request Problem Information (MQTT 5.0 sections 3.1.2.11.6 and 3.1.2.11.7), and for the Retain Available and the
	// Wildcard, Subscription Identifier and Shared Subscription availability (sections 3.2.2.3.5, 3.2.2.3.11 to 3.2.2.3.13). The Payload Format
	// Indicator (section 3.1.3.2.3) is given only the values 0 and 1, and ConnectPackets.h applies the same check to it.
	Result<std::optional<bool>> FindFlag(PropertyIdentifier identifier) const {
		std::optional<uint8> value = FindByte(identifier);
		if (!value.has_value()) {
			return std::optional<bool>{};
		}

		if (*value > 1U) {
			return ResultStatus::protocolError;
		}

		return std::optional<bool>{ *value == 1U };
	}


private:
	explicit PropertyReader(std::span<const uint8> checkedBlock) : block(checkedBlock) {
	}
};


class PropertyWriter;


// The User Properties of a packet, as a view that can be iterated (MQTT 5.0 sections 2.2.2.2 and 3.1.2.11.8). Its bytes are the block of a
// packet that PropertyReader::Read has checked, or entries that Create has checked. The cursor returns the User Property entries of the block
// in their order and skips the others, so a view of a received block and a view of user-made entries are read the same way.
class UserPropertyView {
	std::span<const uint8> block;


public:
	UserPropertyView() = default;


	// The bytes of a block that PropertyReader::Read has checked. The view returns the User Property entries in it.
	explicit UserPropertyView(std::span<const uint8> checkedBlock) : block(checkedBlock) {
	}


	// Checks entries made by the caller for a packet: the bytes must be User Property entries only (identifier 0x26 and a valid UTF-8 String
	// Pair each), and nothing else. The entries are written into the packet as they are.
	static Result<UserPropertyView> Create(std::span<const uint8> entries) {
		std::size_t position = 0;
		while (position < entries.size()) {
			PropertyEntry entry;
			Result<std::size_t> consumed = ReadPropertyEntry(entries.subspan(position), entry);
			if (consumed.IsErr()) {
				return ResultStatus::invalidData;
			}

			if (entry.identifier != PropertyIdentifier::UserProperty) {
				return ResultStatus::invalidData;
			}

			position += consumed.Value();
		}

		return UserPropertyView(entries);
	}


	PropertyCursor GetCursor() const {
		return PropertyCursor(block, PropertyIdentifier::UserProperty);
	}


	// The number of bytes that the User Property entries take in the packet, identifiers included. Defined after PropertyWriter.
	std::size_t GetSize() const;


	// Writes the User Property entries in their order. Defined after PropertyWriter.
	ResultStatus Write(PropertyWriter& properties) const;
};


// Writes the properties of a packet into a Writer, each as its identifier and then its value (MQTT 5.0 section 2.2.2.2). The caller writes the
// Property Length first, from the sizes that the Get methods give, so that the block is never copied into a second buffer. Each Write method
// checks the room for its own property before it writes anything, and returns invalidData for a string that is not valid UTF-8 or a value that
// does not fit, and bufferOverflow when the property does not fit in the rest of the buffer. A caller that checks the whole packet first, as
// the packets do, sees none of those refusals.
class PropertyWriter {
	Writer& writer;


public:
	explicit PropertyWriter(Writer& outputWriter) : writer(outputWriter) {
	}


	ResultStatus WriteByte(PropertyIdentifier identifier, uint8 value) {
		if (writer.GetFreeSize() < GetByteSize()) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteByte(value);
	}


	ResultStatus WriteTwoByteInteger(PropertyIdentifier identifier, uint16 value) {
		if (writer.GetFreeSize() < GetTwoByteIntegerSize()) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteTwoByteInteger(value);
	}


	ResultStatus WriteFourByteInteger(PropertyIdentifier identifier, uint32 value) {
		if (writer.GetFreeSize() < GetFourByteIntegerSize()) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteFourByteInteger(value);
	}


	ResultStatus WriteVariableByteInteger(PropertyIdentifier identifier, uint32 value) {
		if (value > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		if (writer.GetFreeSize() < GetVariableByteIntegerSize(value)) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteVariableByteInteger(value);
	}


	ResultStatus WriteUtf8String(PropertyIdentifier identifier, std::string_view text) {
		if (!IsValidString(text)) {
			return ResultStatus::invalidData;
		}

		if (writer.GetFreeSize() < GetUtf8StringSize(text)) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteString(text);
	}


	ResultStatus WriteBinaryData(PropertyIdentifier identifier, std::span<const uint8> data) {
		if (data.size() > MaxStringBytes) {
			return ResultStatus::outOfRange;
		}

		if (writer.GetFreeSize() < GetBinaryDataSize(data)) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteBinary(data);
	}


	// A User Property: the identifier, then the name and the value, each with its two-byte length.
	ResultStatus WriteStringPair(PropertyIdentifier identifier, const StringPair& pair) {
		if (!IsValidString(pair.name) || !IsValidString(pair.value)) {
			return ResultStatus::invalidData;
		}

		if (writer.GetFreeSize() < GetStringPairSize(pair)) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>(identifier));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteString(pair.name);
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteString(pair.value);
	}


	// The number of bytes each property takes, identifier included.
	static constexpr std::size_t GetByteSize() {
		return 2U;
	}


	static constexpr std::size_t GetTwoByteIntegerSize() {
		return 3U;
	}


	static constexpr std::size_t GetFourByteIntegerSize() {
		return 5U;
	}


	static std::size_t GetVariableByteIntegerSize(uint32 value) {
		return 1U + Writer::GetVariableByteSize(value);
	}


	static std::size_t GetUtf8StringSize(std::string_view text) {
		return 3U + text.size();
	}


	static std::size_t GetBinaryDataSize(std::span<const uint8> data) {
		return 3U + data.size();
	}


	static std::size_t GetStringPairSize(const StringPair& pair) {
		return 5U + pair.name.size() + pair.value.size();
	}
};


inline std::size_t UserPropertyView::GetSize() const {
	std::size_t total = 0U;
	PropertyCursor cursor = GetCursor();
	PropertyEntry entry;
	while (cursor.Next(entry)) {
		Result<StringPair> pair = entry.AsStringPair();
		if (pair.IsOk()) {
			total += PropertyWriter::GetStringPairSize(pair.Value());
		}
	}

	return total;
}


// The User Properties that a client gives as name and value pairs (MQTT 5.0 section 2.2.2.2): one User Property per pair, in the order given. The
// pairs are checked and written the way UserPropertyView writes a block, so a pair that Decode would refuse is refused here too.
inline bool AreStringPairsValid(std::span<const StringPair> pairs) {
	for (const StringPair& pair : pairs) {
		if (!IsValidString(pair.name) || !IsValidString(pair.value)) {
			return false;
		}
	}

	return true;
}


inline std::size_t GetStringPairsSize(std::span<const StringPair> pairs) {
	std::size_t total = 0U;
	for (const StringPair& pair : pairs) {
		total += PropertyWriter::GetStringPairSize(pair);
	}

	return total;
}


inline ResultStatus WriteStringPairs(PropertyWriter& properties, std::span<const StringPair> pairs) {
	for (const StringPair& pair : pairs) {
		ResultStatus status = properties.WriteStringPair(PropertyIdentifier::UserProperty, pair);
		if (status != ResultStatus::ok) {
			return status;
		}
	}

	return ResultStatus::ok;
}


inline ResultStatus UserPropertyView::Write(PropertyWriter& properties) const {
	PropertyCursor cursor = GetCursor();
	PropertyEntry entry;
	while (cursor.Next(entry)) {
		Result<StringPair> pair = entry.AsStringPair();
		if (pair.IsErr()) {
			return ResultStatus::invalidData;
		}

		ResultStatus status = properties.WriteStringPair(PropertyIdentifier::UserProperty, pair.Value());
		if (status != ResultStatus::ok) {
			return status;
		}
	}

	return ResultStatus::ok;
}


}
