#pragma once
// The PUBLISH packet of MQTT 5.0 (section 3.3) and its four acknowledgements, PUBACK, PUBREC, PUBREL and PUBCOMP (sections 3.4 to 3.7), in the
// style of ConnectPackets.h. Each packet has GetRemainingLength (where the length is not a constant), Encode and Decode. Encode checks the fields
// first, then the whole packet against the room left in the Writer, and writes nothing when either check fails. Decode takes the flags of the
// fixed header and the body, which is the Remaining Length bytes after the fixed header. The fields are views into the body.
//
// PUBLISH also has EncodeHead, which writes the fixed header and the variable header and not the payload. The Remaining Length in the head still
// counts the payload, so the caller sends the payload bytes after the head, as the 3.1.1 PublishPacket does.
//
// The errors follow section 4.13 and the terminology of section 1.2. A body that does not have the layout of its packet, a property that is not
// allowed in it, and a value that does not fit its type are Malformed Packets, which Decode returns as invalidData. A body that parses but holds
// data that the protocol does not allow is a Protocol Error, which Decode returns as protocolError. Encode returns invalidData for a field that
// Decode would refuse, so that the packet it writes is one that Decode accepts. The rules that the spec gives a status for are cited where they
// are checked; the Version5 types take no ProtocolVersion, as the other Version5 packets do.
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Protocols/Network/Mqtt/Version5/Properties.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt::Version5 {


// The bits of the PUBLISH flags (MQTT 5.0 section 3.3.1): DUP is bit 3, QoS is bits 2 and 1, and RETAIN is bit 0.
inline constexpr uint8 PublishFlagsMask = 0x0FU;
inline constexpr uint8 PublishDuplicateFlag = 0x08U;
inline constexpr uint8 PublishQosMask = 0x06U;
inline constexpr uint8 PublishQosShift = 1U;
inline constexpr uint8 PublishRetainFlag = 0x01U;

// The Packet Identifier field, two bytes (MQTT 5.0 section 2.2.1). PUBLISH carries it only at QoS 1 and 2 (section 3.3.2.2).
inline constexpr uint32 PacketIdentifierLength = 2U;

// The Remaining Length of the short form of PUBACK, PUBREC, PUBREL and PUBCOMP: the Packet Identifier, with the Reason Code 0x00 and no properties
// (MQTT 5.0 sections 3.4.2.1, 3.4.2.2.1 and the same for the others).
inline constexpr uint32 PublishResponseShortRemainingLength = 2U;

// The flags of PUBREL, 0010 (MQTT 5.0 section 3.6.1, MQTT-3.6.1-1). The other three responses take 0000.
inline constexpr uint8 PublishReleaseFlags = 0x02U;


// The Subscription Identifiers of a PUBLISH (MQTT 5.0 section 3.3.2.3.8). A PUBLISH carries one for each subscription that matched it, so the
// identifier repeats, and each is 1 to 268,435,455. To send, the list is a view over the caller's array of values. A list that Decode read is a
// view over the property block of the packet, and iterating it reads the properties in place. Both forms are iterated the same way.
class SubscriptionIdentifierList {
public:
	// The input iterator of the list. It yields each identifier by value, so a range-for works for a list to send and for a decoded one.
	class Iterator {
	public:
		using iterator_concept = std::input_iterator_tag;
		using iterator_category = std::input_iterator_tag;
		using value_type = uint32;
		using difference_type = std::ptrdiff_t;
		using reference = uint32;


	private:
		std::span<const uint32> values;
		PropertyCursor cursor;
		std::size_t index = 0U;
		uint32 current = 0U;
		bool decoded = false;
		bool finished = false;


	public:
		Iterator(const SubscriptionIdentifierList& list, bool atEnd) : values(list.values), cursor(list.block, PropertyIdentifier::SubscriptionIdentifier), decoded(list.decoded), finished(atEnd) {
			if (!finished) {
				Load();
			}
		}


		uint32 operator*() const {
			return current;
		}


		Iterator& operator++() {
			index++;
			Load();
			return *this;
		}


		void operator++(int) {
			++(*this);
		}


		bool operator==(const Iterator& other) const {
			if (finished || other.finished) {
				return finished == other.finished;
			}

			return index == other.index;
		}


	private:
		// Reads the identifier of the next entry into current, or sets finished at the end of the list.
		void Load() {
			if (!decoded) {
				if (index < values.size()) {
					current = values[index];
				} else {
					finished = true;
				}

				return;
			}

			PropertyEntry entry;
			if (!cursor.Next(entry)) {
				finished = true;
				return;
			}

			Result<uint32> identifier = entry.AsVariableByteInteger();
			if (identifier.IsErr()) {
				finished = true;
				return;
			}

			current = identifier.Value();
		}
	};


private:
	friend struct PublishPacket;

	std::span<const uint32> values;
	std::span<const uint8> block;
	bool decoded = false;


public:
	// An empty list, which is what a PUBLISH with no matching subscription carries.
	SubscriptionIdentifierList() = default;


	// A list to send, a view over the caller's array. The list is not copied.
	explicit SubscriptionIdentifierList(std::span<const uint32> identifiersToSend) : values(identifiersToSend) {
	}


	Iterator begin() const {
		return Iterator{ *this, false };
	}


	Iterator end() const {
		return Iterator{ *this, true };
	}


	// The bytes of the entries: the identifier of each one, then its Variable Byte Integer, as the properties are written.
	std::size_t GetSize() const {
		std::size_t total = 0U;
		for (uint32 identifier : *this) {
			total += PropertyWriter::GetVariableByteIntegerSize(identifier);
		}

		return total;
	}


	// Writes each identifier as a property. The values are checked by the packet before this is called.
	ResultStatus Write(PropertyWriter& properties) const {
		for (uint32 identifier : *this) {
			ResultStatus status = properties.WriteVariableByteInteger(PropertyIdentifier::SubscriptionIdentifier, identifier);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


private:
	// A list over the property block of a packet that PropertyReader::Read has checked. The bool only tells this constructor from the one above.
	SubscriptionIdentifierList(std::span<const uint8> checkedBlock, bool fromBlock) : block(checkedBlock), decoded(fromBlock) {
	}
};


// The PUBLISH packet, which carries an Application Message (MQTT 5.0 section 3.3). The topic is a Topic Name, and it may be empty when a Topic
// Alias is present (section 3.3.2.3.4). The Packet Identifier is used only at QoS 1 and 2. The properties follow section 3.3.2.3, and the payload
// is the rest of the packet after the properties, and it may be empty (section 3.3.3). Decode gives the topic, the payload and the views of the
// properties into the body, which must outlive the packet.
struct PublishPacket {
	bool duplicate = false;
	QualityOfService quality = QualityOfService::AtMostOnce;
	bool retain = false;
	std::string_view topic;
	uint16 packetIdentifier = 0U;
	// Zero is refused (MQTT 5.0 section 3.3.2.3.4, MQTT-3.3.2-8).
	std::optional<uint16> topicAlias;
	// True for UTF-8 character data, false for unspecified bytes (section 3.3.2.3.2).
	std::optional<bool> payloadFormatIndicator;
	std::optional<uint32> messageExpiryInterval;
	// A UTF-8 Topic Name with no wildcard (section 3.3.2.3.5, MQTT-3.3.2-14).
	std::optional<std::string_view> responseTopic;
	std::optional<std::span<const uint8>> correlationData;
	std::optional<std::string_view> contentType;
	SubscriptionIdentifierList subscriptionIdentifiers;
	UserPropertyView userProperties;
	// The User Properties to send, as name and value pairs, written after userProperties in their order (MQTT 5.0 section 3.3.2.3.7).
	std::span<const StringPair> userPropertyPairs;
	std::span<const uint8> payload;


	// The Remaining Length: the variable header and the payload. The fields are checked first, and a length above MaxVariableByteInteger returns
	// outOfRange.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (GetPropertiesSize() > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = GetVariableHeaderLength() + payload.size();
		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header, the variable header and the payload. It returns bufferOverflow and writes nothing when the packet does not fit in the
	// rest of the buffer; the other refusals are those of GetRemainingLength.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = EncodeHead(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteBytes(payload);
	}


	// Writes the fixed header and the variable header, and not the payload. The Remaining Length in the fixed header still counts the payload, so the
	// caller must write exactly payload.size() bytes after the head. The head is checked against the room left in the Writer, and writes nothing
	// when it does not fit (bufferOverflow).
	ResultStatus EncodeHead(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t headSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + GetVariableHeaderLength();
		if (writer.GetFreeSize() < headSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::Publish, GetFlags(), remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteString(topic);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (quality != QualityOfService::AtMostOnce) {
			status = writer.WriteTwoByteInteger(packetIdentifier);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return WriteProperties(writer);
	}


	// The bytes of the Property Length and the properties, as EncodeHead writes them after the Topic Name and the Packet Identifier. The fields must be
	// checked, as the packet checks them in Encode. The stored form of a message (Client.h) is these bytes and then the payload.
	std::size_t GetPropertyBlockSize() const {
		std::size_t propertiesSize = GetPropertiesSize();
		return Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
	}


	// Reads the body of a PUBLISH. The flags are the low nibble of the fixed header: DUP, QoS and RETAIN. The rules, with the reason of each:
	//   a QoS of 3, with both QoS bits set, is a Malformed Packet (MQTT-3.3.1-4), invalidData;
	//   DUP 1 with QoS 0 is a Protocol Error (MQTT-3.3.1-2), protocolError;
	//   a Topic Name with a wildcard is a Protocol Error (MQTT-3.3.2-2), and an empty one with no Topic Alias is a Protocol Error (section 3.3.2.3.4);
	//   a Topic Alias of 0 is a Protocol Error (MQTT-3.3.2-8), and so is a Response Topic with a wildcard (MQTT-3.3.2-14);
	//   a Packet Identifier of 0 at QoS above 0 is a Protocol Error (MQTT-2.3.1-1);
	//   a property that repeats where it may not, and a Subscription Identifier of 0, are Protocol Errors (section 2.2.2.2);
	//   a property that is not allowed in PUBLISH, or a value that does not fit its type, is a Malformed Packet (invalidData).
	static Result<PublishPacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags > PublishFlagsMask) {
			return ResultStatus::invalidData;
		}

		uint8 qualityValue = static_cast<uint8>((flags & PublishQosMask) >> PublishQosShift);
		// MQTT-3.3.1-4: a PUBLISH with both QoS bits set to 1 is a Malformed Packet, and the receiver closes the Network Connection.
		if (qualityValue > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
			return ResultStatus::invalidData;
		}

		PublishPacket packet;
		packet.quality = static_cast<QualityOfService>(qualityValue);
		packet.duplicate = (flags & PublishDuplicateFlag) != 0U;
		packet.retain = (flags & PublishRetainFlag) != 0U;

		// MQTT-3.3.1-2: the DUP flag is 0 for every QoS 0 message.
		if (packet.duplicate && packet.quality == QualityOfService::AtMostOnce) {
			return ResultStatus::protocolError;
		}

		Reader reader{ body };
		Result<std::string_view> topicName = reader.ReadString();
		if (topicName.IsErr()) {
			return ResultStatus::invalidData;
		}

		packet.topic = topicName.Value();
		if (packet.quality != QualityOfService::AtMostOnce) {
			Result<uint16> identifier = reader.ReadTwoByteInteger();
			if (identifier.IsErr()) {
				return ResultStatus::invalidData;
			}

			// MQTT-2.3.1-1: a PUBLISH with QoS above 0 carries a non-zero Packet Identifier.
			if (identifier.Value() == 0U) {
				return ResultStatus::protocolError;
			}

			packet.packetIdentifier = identifier.Value();
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::Publish), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		PropertyReader readProperties = properties.Value();
		std::optional<uint16> topicAlias = readProperties.FindTwoByteInteger(PropertyIdentifier::TopicAlias);
		// MQTT-3.3.2-8: a Topic Alias of 0 is not permitted.
		if (topicAlias.has_value() && *topicAlias == 0U) {
			return ResultStatus::protocolError;
		}

		// Section 3.3.2.3.4: a zero length Topic Name is a Protocol Error when there is no Topic Alias.
		if (packet.topic.empty() && !topicAlias.has_value()) {
			return ResultStatus::protocolError;
		}

		// MQTT-3.3.2-2: the Topic Name has no wildcard. MQTT-4.7.3-1: a non-empty one is at least one character long.
		if (!packet.topic.empty() && !Topic::IsValidName(packet.topic)) {
			return ResultStatus::protocolError;
		}

		packet.topicAlias = topicAlias;
		Result<std::optional<bool>> payloadFormatIndicator = readProperties.FindFlag(PropertyIdentifier::PayloadFormatIndicator);
		if (payloadFormatIndicator.IsErr()) {
			return payloadFormatIndicator.Error();
		}

		packet.payloadFormatIndicator = payloadFormatIndicator.Value();
		packet.messageExpiryInterval = readProperties.FindFourByteInteger(PropertyIdentifier::MessageExpiryInterval);
		packet.responseTopic = readProperties.FindUtf8String(PropertyIdentifier::ResponseTopic);
		// MQTT-3.3.2-14: the Response Topic has no wildcard. It is a Topic Name, so it is not empty (MQTT-4.7.3-1).
		if (packet.responseTopic.has_value() && !Topic::IsValidName(*packet.responseTopic)) {
			return ResultStatus::protocolError;
		}

		packet.correlationData = readProperties.FindBinaryData(PropertyIdentifier::CorrelationData);
		packet.contentType = readProperties.FindUtf8String(PropertyIdentifier::ContentType);
		packet.subscriptionIdentifiers = SubscriptionIdentifierList(readProperties.GetBlock(), true);
		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		packet.payload = body.last(reader.GetRemaining());
		return packet;
	}


	// The Topic Alias of a PUBLISH body, read before Decode refuses it, so that a receiver can answer an alias of 0 or above its maximum with DISCONNECT
	// 0x94 (MQTT 5.0 section 3.3.4, the rule of Topic Alias 0 and above the maximum), and not with the 0x82 that Decode gives a zero alias. It reads the
	// Topic Name, the Packet Identifier and the properties as Decode does, and returns nothing when they do not read: Decode then refuses the body.
	static std::optional<uint16> ReadTopicAlias(uint8 flags, std::span<const uint8> body) {
		Reader reader{ body };
		Result<std::string_view> topicName = reader.ReadString();
		if (topicName.IsErr()) {
			return std::nullopt;
		}

		uint8 qualityValue = static_cast<uint8>((flags & PublishQosMask) >> PublishQosShift);
		if (qualityValue != 0U) {
			Result<uint16> identifier = reader.ReadTwoByteInteger();
			if (identifier.IsErr()) {
				return std::nullopt;
			}
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::Publish), reader);
		if (properties.IsErr()) {
			return std::nullopt;
		}

		PropertyReader readProperties = properties.Value();
		return readProperties.FindTwoByteInteger(PropertyIdentifier::TopicAlias);
	}


private:
	// The fields that the spec does not allow are refused here, before anything is written, with invalidData.
	ResultStatus CheckFields() const {
		// MQTT-3.3.1-4: a QoS of 3 is not allowed.
		if (static_cast<uint8>(quality) > static_cast<uint8>(QualityOfService::ExactlyOnce)) {
			return ResultStatus::invalidData;
		}

		// MQTT-3.3.1-2: the DUP flag is 0 for every QoS 0 message.
		if (duplicate && quality == QualityOfService::AtMostOnce) {
			return ResultStatus::invalidData;
		}

		if (topic.empty()) {
			// Section 3.3.2.3.4: the Topic Name may be empty only with a Topic Alias.
			if (!topicAlias.has_value()) {
				return ResultStatus::invalidData;
			}
		} else if (!Topic::IsValidName(topic)) {
			// MQTT-3.3.2-2: no wildcard, and a valid UTF-8 string.
			return ResultStatus::invalidData;
		}

		// MQTT-3.3.2-8: a Topic Alias of 0 is not permitted.
		if (topicAlias.has_value() && *topicAlias == 0U) {
			return ResultStatus::invalidData;
		}

		// MQTT-2.3.1-1: a PUBLISH with QoS above 0 carries a non-zero Packet Identifier.
		if (quality != QualityOfService::AtMostOnce && packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		// MQTT-3.3.2-14: the Response Topic has no wildcard and is not empty.
		if (responseTopic.has_value() && !Topic::IsValidName(*responseTopic)) {
			return ResultStatus::invalidData;
		}

		// Section 3.3.2.3.8: each Subscription Identifier is 1 to 268,435,455.
		for (uint32 identifier : subscriptionIdentifiers) {
			if (identifier == 0U) {
				return ResultStatus::invalidData;
			}

			if (identifier > MaxVariableByteInteger) {
				return ResultStatus::outOfRange;
			}
		}

		if (!AreStringPairsValid(userPropertyPairs)) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	// The variable header: the Topic Name with its length, the Packet Identifier when the QoS is above 0, then the Property Length and the properties.
	std::size_t GetVariableHeaderLength() const {
		std::size_t length = 2U + topic.size();
		if (quality != QualityOfService::AtMostOnce) {
			length += PacketIdentifierLength;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		return length + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
	}


	// The properties without their Property Length, in the order of section 3.3.2.3: the Payload Format Indicator, the Message Expiry Interval, the
	// Topic Alias, the Response Topic, the Correlation Data, the User Properties, the Subscription Identifiers and the Content Type.
	std::size_t GetPropertiesSize() const {
		std::size_t size = 0U;
		if (payloadFormatIndicator.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (messageExpiryInterval.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (topicAlias.has_value()) {
			size += PropertyWriter::GetTwoByteIntegerSize();
		}

		if (responseTopic.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*responseTopic);
		}

		if (correlationData.has_value()) {
			size += PropertyWriter::GetBinaryDataSize(*correlationData);
		}

		size += userProperties.GetSize();
		size += GetStringPairsSize(userPropertyPairs);
		size += subscriptionIdentifiers.GetSize();
		if (contentType.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*contentType);
		}

		return size;
	}


	// Writes the Property Length, then the properties in the order that GetPropertiesSize gives. The caller has checked the room and the fields.
	ResultStatus WriteProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		if (payloadFormatIndicator.has_value()) {
			uint8 indicatorValue = *payloadFormatIndicator ? static_cast<uint8>(1U) : static_cast<uint8>(0U);
			status = properties.WriteByte(PropertyIdentifier::PayloadFormatIndicator, indicatorValue);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (messageExpiryInterval.has_value()) {
			status = properties.WriteFourByteInteger(PropertyIdentifier::MessageExpiryInterval, *messageExpiryInterval);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (topicAlias.has_value()) {
			status = properties.WriteTwoByteInteger(PropertyIdentifier::TopicAlias, *topicAlias);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (responseTopic.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ResponseTopic, *responseTopic);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (correlationData.has_value()) {
			status = properties.WriteBinaryData(PropertyIdentifier::CorrelationData, *correlationData);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		status = userProperties.Write(properties);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteStringPairs(properties, userPropertyPairs);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = subscriptionIdentifiers.Write(properties);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (contentType.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ContentType, *contentType);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// The low nibble of the first byte: DUP in bit 3, QoS in bits 2 and 1, RETAIN in bit 0 (MQTT 5.0 section 3.3.1).
	uint8 GetFlags() const {
		uint8 flags = static_cast<uint8>(static_cast<uint8>(quality) << PublishQosShift);
		if (duplicate) {
			flags = static_cast<uint8>(flags | PublishDuplicateFlag);
		}

		if (retain) {
			flags = static_cast<uint8>(flags | PublishRetainFlag);
		}

		return flags;
	}
};


// The PUBACK, PUBREC, PUBREL and PUBCOMP packets, which answer a PUBLISH at QoS 1 and 2 (MQTT 5.0 sections 3.4 to 3.7). The type field says which of
// the four it is. Each carries the Packet Identifier, a Reason Code that the packet may carry (sections 3.4.2.1, 3.5.2.1, 3.6.2.1 and 3.7.2.1), and the
// Reason String and User Properties. Remaining Length 2 is the Reason Code 0x00 with no properties, and Remaining Length 3 is a Reason Code with no
// properties; Encode writes the first when the reason is Success and there are no properties.
struct PublishResponsePacket {
	PacketType type = PacketType::PublishAcknowledge;
	uint16 packetIdentifier = 0U;
	ReasonCode reasonCode = ReasonCode::Success;
	std::optional<std::string_view> reasonString;
	UserPropertyView userProperties;


	// The Remaining Length: 2 for the short form, otherwise the Packet Identifier, the Reason Code, the Property Length and the properties.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsShortForm()) {
			return PublishResponseShortRemainingLength;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = PacketIdentifierLength + 1U + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the buffer;
	// the other refusals are those of GetRemainingLength.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ type, GetRequiredFlags(type), remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteTwoByteInteger(packetIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsShortForm()) {
			return ResultStatus::ok;
		}

		status = writer.WriteByte(static_cast<uint8>(reasonCode));
		if (status != ResultStatus::ok) {
			return status;
		}

		return WriteProperties(writer);
	}


	// Reads the body of one of the four. The flags must be those of the type: 0010 for PUBREL and 0000 for the others (MQTT-3.6.1-1 for PUBREL, and
	// MQTT-2.1.3-1 for the rest), invalidData otherwise. The body is the Packet Identifier, then nothing (Remaining Length 2), or the Reason Code
	// (Remaining Length 3), or the Reason Code, the Property Length and the properties. A Packet Identifier of 0 is a Protocol Error (MQTT-2.3.1-1).
	// A Reason Code that the packet may not carry is a Protocol Error (sections 3.4.2.1 to 3.7.2.1), and a property that is not allowed in it, or a
	// value that does not fit, is a Malformed Packet.
	static Result<PublishResponsePacket> Decode(PacketType packetType, uint8 flags, std::span<const uint8> body) {
		if (!IsResponseType(packetType)) {
			return ResultStatus::invalidData;
		}

		if (flags != GetRequiredFlags(packetType)) {
			return ResultStatus::invalidData;
		}

		Reader reader{ body };
		Result<uint16> identifier = reader.ReadTwoByteInteger();
		if (identifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (identifier.Value() == 0U) {
			return ResultStatus::protocolError;
		}

		PublishResponsePacket packet;
		packet.type = packetType;
		packet.packetIdentifier = identifier.Value();
		if (reader.GetRemaining() == 0U) {
			return packet;
		}

		Result<uint8> reason = reader.ReadByte();
		if (reason.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (!IsReasonCodeAllowed(reason.Value(), packetType)) {
			return ResultStatus::protocolError;
		}

		packet.reasonCode = static_cast<ReasonCode>(reason.Value());
		if (reader.GetRemaining() == 0U) {
			return packet;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(packetType), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		if (reader.GetRemaining() != 0U) {
			return ResultStatus::invalidData;
		}

		PropertyReader readProperties = properties.Value();
		packet.reasonString = readProperties.FindUtf8String(PropertyIdentifier::ReasonString);
		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		return packet;
	}


private:
	ResultStatus CheckFields() const {
		if (!IsResponseType(type)) {
			return ResultStatus::invalidData;
		}

		// MQTT-2.3.1-1: the Packet Identifier is not 0.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		if (!IsReasonCodeAllowed(reasonCode, type)) {
			return ResultStatus::invalidData;
		}

		if (reasonString.has_value() && !IsValidString(*reasonString)) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	bool IsShortForm() const {
		return reasonCode == ReasonCode::Success && GetPropertiesSize() == 0U;
	}


	std::size_t GetPropertiesSize() const {
		std::size_t size = userProperties.GetSize();
		if (reasonString.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*reasonString);
		}

		return size;
	}


	ResultStatus WriteProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		if (reasonString.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ReasonString, *reasonString);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return userProperties.Write(properties);
	}


	static bool IsResponseType(PacketType responseType) {
		return responseType == PacketType::PublishAcknowledge || responseType == PacketType::PublishReceived ||
			responseType == PacketType::PublishRelease || responseType == PacketType::PublishComplete;
	}


	// PUBREL takes 0010 and the other three take 0000 (MQTT 5.0 section 2.1.3).
	static uint8 GetRequiredFlags(PacketType responseType) {
		if (responseType == PacketType::PublishRelease) {
			return PublishReleaseFlags;
		}

		return 0U;
	}
};


}
