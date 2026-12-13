#pragma once
// The CONNECT, CONNACK, DISCONNECT and AUTH packets of MQTT 5.0 (sections 3.1, 3.2, 3.14 and 3.15), and the PINGREQ and PINGRESP packets,
// which MQTT 5.0 does not change (sections 3.12 and 3.13). Each packet has GetRemainingLength (where the length is not a constant), Encode and
// Decode, in the style of ConnectPacket.h for MQTT 3.1.1. Encode checks the fields first, then the whole packet against the room left in the
// Writer, and writes nothing when either check fails. Decode takes the flags of the fixed header and the body, which is the Remaining Length
// bytes after the fixed header. The fields are views into the body.
//
// The errors follow section 4.13. A body that does not have the layout of its packet, a property that is not allowed in it, and a value that
// does not fit its type are Malformed Packets, which Decode returns as invalidData. A body that parses but breaks a MUST is a Protocol Error,
// which Decode returns as protocolError. A CONNECT whose protocol level is not 5 returns notSupported, so that the server can answer with the
// Unsupported Protocol Version code (MQTT 5.0 section 3.1.2.2). Encode returns invalidData for a field that Decode would refuse, so that the
// packet it writes is one that Decode accepts. The packets that part 1b adds (PUBLISH, its acknowledgements, SUBSCRIBE and UNSUBSCRIBE) are
// not here.
//
// The packets use the same flag constants and names as ConnectPacket.h, in this namespace, so that the two can be compared line by line.
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Protocols/Network/Mqtt/Version5/Properties.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt::Version5 {


// The protocol name, two bytes of length then "MQTT" (MQTT 5.0 section 3.1.2.1).
inline constexpr std::string_view ProtocolName = "MQTT";

// The bits of the connect flags (MQTT 5.0 section 3.1.2.3). Bit 1 is Clean Start, which MQTT 3.1.1 calls Clean Session. Bits 3 and 4 hold the
// Will QoS, so they are a mask and a shift.
inline constexpr uint8 ConnectReservedFlag = 0x01U;
inline constexpr uint8 ConnectCleanStartFlag = 0x02U;
inline constexpr uint8 ConnectWillFlag = 0x04U;
inline constexpr uint8 ConnectWillQosMask = 0x18U;
inline constexpr uint8 ConnectWillQosShift = 3U;
inline constexpr uint8 ConnectWillRetainFlag = 0x20U;
inline constexpr uint8 ConnectPasswordFlag = 0x40U;
inline constexpr uint8 ConnectUserNameFlag = 0x80U;

// The Will QoS that the spec does not allow: "A value of 3 (0x03) is a Malformed Packet" (MQTT 5.0 section 3.1.2.6, MQTT-3.1.2-12).
inline constexpr uint8 InvalidWillQos = 3U;

// The variable header of CONNECT before its properties: the protocol name with its length (6 bytes), the protocol level, the connect flags and
// the keep alive (MQTT 5.0 section 3.1.2).
inline constexpr std::size_t ConnectFixedVariableHeaderLength = 10U;

// The bits of the connect acknowledge flags (MQTT 5.0 section 3.2.2.1): bit 0 is Session Present, and bits 7 to 1 are reserved.
inline constexpr uint8 ConnectAcknowledgeSessionPresentFlag = 0x01U;
inline constexpr uint8 ConnectAcknowledgeReservedMask = 0xFEU;


// The flag byte of a property whose value is 0 or 1 (MQTT 5.0 sections 3.1.2.11.6, 3.2.2.3.5 and so on).
inline uint8 GetFlagByte(bool value) {
	if (value) {
		return static_cast<uint8>(1U);
	}

	return static_cast<uint8>(0U);
}


// The Will Message of a CONNECT packet (MQTT 5.0 sections 3.1.2.5 to 3.1.2.7 and 3.1.3.2 to 3.1.3.4): the message that the server publishes
// when the network connection closes without a DISCONNECT. The topic and the message are views into the packet. The Will Properties are the
// optional fields, and each one is the property of the same name in section 3.1.3.2.
struct WillMessage {
	std::string_view topic;
	std::span<const uint8> message;
	QualityOfService quality = QualityOfService::AtMostOnce;
	bool retain = false;
	std::optional<uint32> willDelayInterval;
	// True for UTF-8 character data, false for unspecified bytes (section 3.1.3.2.3).
	std::optional<bool> payloadFormatIndicator;
	std::optional<uint32> messageExpiryInterval;
	std::optional<std::string_view> contentType;
	std::optional<std::string_view> responseTopic;
	std::optional<std::span<const uint8>> correlationData;
	UserPropertyView userProperties;
	// The User Properties given as name and value pairs, written after the view above (section 3.1.3.2.5).
	std::span<const StringPair> userPropertyPairs;


	// The Will Properties without their Property Length, as they are written.
	std::size_t GetPropertiesSize() const {
		std::size_t size = 0U;
		if (willDelayInterval.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (payloadFormatIndicator.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (messageExpiryInterval.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (contentType.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*contentType);
		}

		if (responseTopic.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*responseTopic);
		}

		if (correlationData.has_value()) {
			size += PropertyWriter::GetBinaryDataSize(*correlationData);
		}

		size += userProperties.GetSize();
		size += GetStringPairsSize(userPropertyPairs);
		return size;
	}


	// Writes the Will Properties without their Property Length. The caller has checked the room and the fields.
	ResultStatus WriteProperties(PropertyWriter& properties) const {
		ResultStatus status = ResultStatus::ok;
		if (willDelayInterval.has_value()) {
			status = properties.WriteFourByteInteger(PropertyIdentifier::WillDelayInterval, *willDelayInterval);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (payloadFormatIndicator.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::PayloadFormatIndicator, GetFlagByte(*payloadFormatIndicator));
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

		if (contentType.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ContentType, *contentType);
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

		ResultStatus pairsStatus = userProperties.Write(properties);
		if (pairsStatus != ResultStatus::ok) {
			return pairsStatus;
		}

		return WriteStringPairs(properties, userPropertyPairs);
	}
};


// The Will Properties of MQTT 5.0 section 3.1.3.2, as a client gives them to CONNECT. They are the fields of WillMessage above, grouped so that
// the client holds them in one member (see Client.h): each optional one is written only when it is set.
struct WillProperties {
	std::optional<uint32> willDelayInterval;
	std::optional<bool> payloadFormatIndicator;
	std::optional<uint32> messageExpiryInterval;
	std::optional<std::string_view> contentType;
	std::optional<std::string_view> responseTopic;
	std::optional<std::span<const uint8>> correlationData;
	std::span<const StringPair> userPropertyPairs;
};


// The Will that a 5.0 client gives in its Connect options: the Will (MQTT 5.0 section 3.1.2.5) with its Will Properties. The client converts it
// into a WillMessage when it sends the CONNECT (Client.h). The 3.1.1 client gives the MQTT 3.1.1 Will, which has no properties.
struct WillWithProperties {
	std::string_view topic;
	std::span<const uint8> message;
	QualityOfService quality = QualityOfService::AtMostOnce;
	bool retain = false;
	WillProperties properties;
};


// The CONNECT packet, the first packet that a client sends (MQTT 5.0 section 3.1). Its protocol level is 5, so Decode refuses any other level
// with notSupported. The fields follow section 3.1.2.11 (the CONNECT properties) and section 3.1.3 (the payload). Decode checks the value rules
// of each property as the comment on it gives, and Encode refuses a value that Decode would refuse.
struct ConnectPacket {
	bool cleanStart = true;
	uint16 keepAliveSeconds = 0U;
	std::string_view clientIdentifier;
	std::optional<WillMessage> will;
	std::optional<std::string_view> userName;
	std::optional<std::span<const uint8>> password;
	std::optional<uint32> sessionExpiryInterval;
	// Zero is refused (MQTT 5.0 section 3.1.2.11.3).
	std::optional<uint16> receiveMaximum;
	// Zero is refused (MQTT 5.0 section 3.1.2.11.4).
	std::optional<uint32> maximumPacketSize;
	std::optional<uint16> topicAliasMaximum;
	std::optional<bool> requestResponseInformation;
	std::optional<bool> requestProblemInformation;
	UserPropertyView userProperties;
	// The User Properties given as name and value pairs, written after the view above (section 3.1.2.11.8).
	std::span<const StringPair> userPropertyPairs;
	std::optional<std::string_view> authenticationMethod;
	// Refused without an Authentication Method (MQTT 5.0 section 3.1.2.11.10).
	std::optional<std::span<const uint8>> authenticationData;


	// The Remaining Length: the variable header, the Property Length and the properties, then the payload. The fields are checked first, and a
	// length above MaxVariableByteInteger returns outOfRange.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = ConnectFixedVariableHeaderLength + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
		length += 2U + clientIdentifier.size();
		if (will.has_value()) {
			std::size_t willPropertiesSize = will->GetPropertiesSize();
			if (willPropertiesSize > MaxVariableByteInteger) {
				return ResultStatus::outOfRange;
			}

			length += Writer::GetVariableByteSize(static_cast<uint32>(willPropertiesSize)) + willPropertiesSize;
			length += 2U + will->topic.size() + 2U + will->message.size();
		}

		if (userName.has_value()) {
			length += 2U + userName->size();
		}

		if (password.has_value()) {
			length += 2U + password->size();
		}

		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header and the packet. It returns bufferOverflow and writes nothing when the packet does not fit in the rest of the
	// buffer; the other refusals are those of GetRemainingLength.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::Connect, 0U, remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteString(ProtocolName);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteByte(static_cast<uint8>(ProtocolVersion::Version5));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteByte(GetConnectFlags());
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteTwoByteInteger(keepAliveSeconds);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WriteConnectProperties(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteString(clientIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (will.has_value()) {
			status = WriteWill(writer);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (userName.has_value()) {
			status = writer.WriteString(*userName);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (password.has_value()) {
			status = writer.WriteBinary(*password);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Reads the body of a CONNECT packet (MQTT 5.0 sections 3.1.2 and 3.1.3). The flags must be 0 (MQTT 2.1.3-1), or protocolError. The protocol
	// name must be "MQTT" (protocolError), and a level other than 5 returns notSupported. The rules that Decode checks, with the reason of each:
	//   the reserved connect flag bit is 0 (MQTT-3.1.2-3), protocolError;
	//   a Will QoS of 3 with the Will Flag is a Malformed Packet (MQTT-3.1.2-12), invalidData;
	//   without the Will Flag, the Will QoS and the Will Retain are 0 (MQTT-3.1.2-11, MQTT-3.1.2-13), protocolError;
	//   the Will Topic is published as a PUBLISH, so it is a Topic Name with no wildcard (MQTT-4.7.0-1), protocolError when it is not;
	//   a Receive Maximum or a Maximum Packet Size of 0 (sections 3.1.2.11.3, 3.1.2.11.4), protocolError;
	//   a Request Response Information or a Request Problem Information that is not 0 or 1 (sections 3.1.2.11.6, 3.1.2.11.7), protocolError;
	//   an Authentication Data without an Authentication Method (section 3.1.2.11.10), protocolError;
	//   a Payload Format Indicator that is not 0 or 1 (section 3.1.3.2.3), protocolError;
	//   a property that repeats where it may not (section 2.2.2.2), protocolError.
	// The Payload has no Password without a User Name rule in MQTT 5.0: that rule of MQTT 3.1.1 is gone, and the Password may come alone.
	static Result<ConnectPacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		Reader reader{ body };
		Result<std::string_view> protocolName = reader.ReadString();
		if (protocolName.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (protocolName.Value() != ProtocolName) {
			return ResultStatus::protocolError;
		}

		Result<uint8> level = reader.ReadByte();
		if (level.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (level.Value() != static_cast<uint8>(ProtocolVersion::Version5)) {
			return ResultStatus::notSupported;
		}

		Result<uint8> connectFlags = reader.ReadByte();
		if (connectFlags.IsErr()) {
			return ResultStatus::invalidData;
		}

		uint8 flagBits = connectFlags.Value();
		if ((flagBits & ConnectReservedFlag) != 0U) {
			return ResultStatus::protocolError;
		}

		bool willFlag = (flagBits & ConnectWillFlag) != 0U;
		bool willRetain = (flagBits & ConnectWillRetainFlag) != 0U;
		bool userNameFlag = (flagBits & ConnectUserNameFlag) != 0U;
		bool passwordFlag = (flagBits & ConnectPasswordFlag) != 0U;
		uint8 willQos = static_cast<uint8>((flagBits & ConnectWillQosMask) >> ConnectWillQosShift);
		if (willFlag && willQos == InvalidWillQos) {
			return ResultStatus::invalidData;
		}

		if (!willFlag && (willQos != 0U || willRetain)) {
			return ResultStatus::protocolError;
		}

		Result<uint16> keepAlive = reader.ReadTwoByteInteger();
		if (keepAlive.IsErr()) {
			return ResultStatus::invalidData;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::Connect), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		PropertyReader connectProperties = properties.Value();
		std::optional<uint16> receiveMaximum = connectProperties.FindTwoByteInteger(PropertyIdentifier::ReceiveMaximum);
		if (receiveMaximum.has_value() && *receiveMaximum == 0U) {
			return ResultStatus::protocolError;
		}

		std::optional<uint32> maximumPacketSize = connectProperties.FindFourByteInteger(PropertyIdentifier::MaximumPacketSize);
		if (maximumPacketSize.has_value() && *maximumPacketSize == 0U) {
			return ResultStatus::protocolError;
		}

		Result<std::optional<bool>> requestResponseInformation = connectProperties.FindFlag(PropertyIdentifier::RequestResponseInformation);
		if (requestResponseInformation.IsErr()) {
			return requestResponseInformation.Error();
		}

		Result<std::optional<bool>> requestProblemInformation = connectProperties.FindFlag(PropertyIdentifier::RequestProblemInformation);
		if (requestProblemInformation.IsErr()) {
			return requestProblemInformation.Error();
		}

		std::optional<std::string_view> authenticationMethod = connectProperties.FindUtf8String(PropertyIdentifier::AuthenticationMethod);
		std::optional<std::span<const uint8>> authenticationData = connectProperties.FindBinaryData(PropertyIdentifier::AuthenticationData);
		if (authenticationData.has_value() && !authenticationMethod.has_value()) {
			return ResultStatus::protocolError;
		}

		ConnectPacket packet;
		packet.cleanStart = (flagBits & ConnectCleanStartFlag) != 0U;
		packet.keepAliveSeconds = keepAlive.Value();
		packet.sessionExpiryInterval = connectProperties.FindFourByteInteger(PropertyIdentifier::SessionExpiryInterval);
		packet.receiveMaximum = receiveMaximum;
		packet.maximumPacketSize = maximumPacketSize;
		packet.topicAliasMaximum = connectProperties.FindTwoByteInteger(PropertyIdentifier::TopicAliasMaximum);
		packet.requestResponseInformation = requestResponseInformation.Value();
		packet.requestProblemInformation = requestProblemInformation.Value();
		packet.userProperties = UserPropertyView(connectProperties.GetBlock());
		packet.authenticationMethod = authenticationMethod;
		packet.authenticationData = authenticationData;

		Result<std::string_view> clientIdentifier = reader.ReadString();
		if (clientIdentifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		packet.clientIdentifier = clientIdentifier.Value();
		if (willFlag) {
			Result<WillMessage> will = DecodeWill(reader, willRetain, willQos);
			if (will.IsErr()) {
				return will.Error();
			}

			packet.will = will.Value();
		}

		if (userNameFlag) {
			Result<std::string_view> userName = reader.ReadString();
			if (userName.IsErr()) {
				return ResultStatus::invalidData;
			}

			packet.userName = userName.Value();
		}

		if (passwordFlag) {
			Result<std::span<const uint8>> password = reader.ReadBinary();
			if (password.IsErr()) {
				return ResultStatus::invalidData;
			}

			packet.password = password.Value();
		}

		if (reader.GetRemaining() != 0U) {
			return ResultStatus::invalidData;
		}

		return packet;
	}


private:
	// The fields that Encode would write wrongly, or that Decode refuses, are refused here before anything is written. The strings must be valid
	// UTF-8 (MQTT 1.5.4), and a value rule of the Decode is refused with invalidData, because it is a caller's error.
	ResultStatus CheckFields() const {
		if (!IsValidString(clientIdentifier)) {
			return ResultStatus::invalidData;
		}

		if (!AreStringPairsValid(userPropertyPairs)) {
			return ResultStatus::invalidData;
		}

		if (will.has_value() && !AreStringPairsValid(will->userPropertyPairs)) {
			return ResultStatus::invalidData;
		}

		if (receiveMaximum.has_value() && *receiveMaximum == 0U) {
			return ResultStatus::invalidData;
		}

		if (maximumPacketSize.has_value() && *maximumPacketSize == 0U) {
			return ResultStatus::invalidData;
		}

		if (authenticationData.has_value() && !authenticationMethod.has_value()) {
			return ResultStatus::invalidData;
		}

		if (authenticationMethod.has_value() && !IsValidString(*authenticationMethod)) {
			return ResultStatus::invalidData;
		}

		if (authenticationData.has_value() && authenticationData->size() > MaxStringBytes) {
			return ResultStatus::outOfRange;
		}

		if (userName.has_value() && !IsValidString(*userName)) {
			return ResultStatus::invalidData;
		}

		if (password.has_value() && password->size() > MaxStringBytes) {
			return ResultStatus::outOfRange;
		}

		if (will.has_value()) {
			if (!Topic::IsValidName(will->topic)) {
				return ResultStatus::invalidData;
			}

			if (static_cast<uint8>(will->quality) > 2U) {
				return ResultStatus::invalidData;
			}

			if (will->message.size() > MaxStringBytes) {
				return ResultStatus::outOfRange;
			}

			if (will->contentType.has_value() && !IsValidString(*will->contentType)) {
				return ResultStatus::invalidData;
			}

			if (will->responseTopic.has_value() && !IsValidString(*will->responseTopic)) {
				return ResultStatus::invalidData;
			}

			if (will->correlationData.has_value() && will->correlationData->size() > MaxStringBytes) {
				return ResultStatus::outOfRange;
			}
		}

		return ResultStatus::ok;
	}


	// The connect flags byte (MQTT 5.0 section 3.1.2.3). The Will QoS takes bits 3 and 4, and the other bits are set from the optional fields.
	uint8 GetConnectFlags() const {
		uint8 flags = 0U;
		if (cleanStart) {
			flags = static_cast<uint8>(flags | ConnectCleanStartFlag);
		}

		if (will.has_value()) {
			flags = static_cast<uint8>(flags | ConnectWillFlag);
			flags = static_cast<uint8>(flags | (static_cast<uint8>(will->quality) << ConnectWillQosShift));
			if (will->retain) {
				flags = static_cast<uint8>(flags | ConnectWillRetainFlag);
			}
		}

		if (password.has_value()) {
			flags = static_cast<uint8>(flags | ConnectPasswordFlag);
		}

		if (userName.has_value()) {
			flags = static_cast<uint8>(flags | ConnectUserNameFlag);
		}

		return flags;
	}


	// The CONNECT properties without their Property Length.
	std::size_t GetPropertiesSize() const {
		std::size_t size = 0U;
		if (sessionExpiryInterval.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (receiveMaximum.has_value()) {
			size += PropertyWriter::GetTwoByteIntegerSize();
		}

		if (maximumPacketSize.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (topicAliasMaximum.has_value()) {
			size += PropertyWriter::GetTwoByteIntegerSize();
		}

		if (requestResponseInformation.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (requestProblemInformation.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		size += userProperties.GetSize();
		size += GetStringPairsSize(userPropertyPairs);
		if (authenticationMethod.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*authenticationMethod);
		}

		if (authenticationData.has_value()) {
			size += PropertyWriter::GetBinaryDataSize(*authenticationData);
		}

		return size;
	}


	// The Property Length, then the properties. The caller has checked the room.
	ResultStatus WriteConnectProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		if (sessionExpiryInterval.has_value()) {
			status = properties.WriteFourByteInteger(PropertyIdentifier::SessionExpiryInterval, *sessionExpiryInterval);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (receiveMaximum.has_value()) {
			status = properties.WriteTwoByteInteger(PropertyIdentifier::ReceiveMaximum, *receiveMaximum);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (maximumPacketSize.has_value()) {
			status = properties.WriteFourByteInteger(PropertyIdentifier::MaximumPacketSize, *maximumPacketSize);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (topicAliasMaximum.has_value()) {
			status = properties.WriteTwoByteInteger(PropertyIdentifier::TopicAliasMaximum, *topicAliasMaximum);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (requestResponseInformation.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::RequestResponseInformation, GetFlagByte(*requestResponseInformation));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (requestProblemInformation.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::RequestProblemInformation, GetFlagByte(*requestProblemInformation));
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

		if (authenticationMethod.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::AuthenticationMethod, *authenticationMethod);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (authenticationData.has_value()) {
			status = properties.WriteBinaryData(PropertyIdentifier::AuthenticationData, *authenticationData);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// The Will Properties with their Property Length, then the Will Topic and the Will Payload (MQTT 5.0 section 3.1.3).
	ResultStatus WriteWill(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(will->GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		status = will->WriteProperties(properties);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteString(will->topic);
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteBinary(will->message);
	}


	// Reads the Will Properties, the Will Topic and the Will Payload (MQTT 5.0 sections 3.1.3.2 to 3.1.3.4), with the rules that the properties
	// give. The Will Message is published as a PUBLISH to the Will Topic (section 3.1.2.5), so the topic must be a Topic Name, which has no
	// wildcard (MQTT-4.7.0-1): a topic that is not one is a Protocol Error, as it is in MQTT 3.1.1.
	static Result<WillMessage> DecodeWill(Reader& reader, bool willRetain, uint8 willQos) {
		Result<PropertyReader> willProperties = PropertyReader::Read(WillPropertiesSet, reader);
		if (willProperties.IsErr()) {
			return willProperties.Error();
		}

		PropertyReader readWillProperties = willProperties.Value();
		Result<std::optional<bool>> payloadFormatIndicator = readWillProperties.FindFlag(PropertyIdentifier::PayloadFormatIndicator);
		if (payloadFormatIndicator.IsErr()) {
			return payloadFormatIndicator.Error();
		}

		Result<std::string_view> topic = reader.ReadString();
		if (topic.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (!Topic::IsValidName(topic.Value())) {
			return ResultStatus::protocolError;
		}

		Result<std::span<const uint8>> message = reader.ReadBinary();
		if (message.IsErr()) {
			return ResultStatus::invalidData;
		}

		WillMessage will;
		will.topic = topic.Value();
		will.message = message.Value();
		will.quality = static_cast<QualityOfService>(willQos);
		will.retain = willRetain;
		will.willDelayInterval = readWillProperties.FindFourByteInteger(PropertyIdentifier::WillDelayInterval);
		will.payloadFormatIndicator = payloadFormatIndicator.Value();
		will.messageExpiryInterval = readWillProperties.FindFourByteInteger(PropertyIdentifier::MessageExpiryInterval);
		will.contentType = readWillProperties.FindUtf8String(PropertyIdentifier::ContentType);
		will.responseTopic = readWillProperties.FindUtf8String(PropertyIdentifier::ResponseTopic);
		will.correlationData = readWillProperties.FindBinaryData(PropertyIdentifier::CorrelationData);
		will.userProperties = UserPropertyView(readWillProperties.GetBlock());
		return will;
	}
};


// The CONNACK packet, the server's answer to CONNECT (MQTT 5.0 section 3.2). The reason code is one of the codes of section 3.2.2.2. Decode checks
// the rules that the spec gives on the acknowledge flags, the reason code and each property, as the comment on Decode lists them.
struct ConnectAcknowledgePacket {
	bool sessionPresent = false;
	ReasonCode reasonCode = ReasonCode::Success;
	std::optional<uint32> sessionExpiryInterval;
	// Zero is refused (MQTT 5.0 section 3.2.2.3.3).
	std::optional<uint16> receiveMaximum;
	// Zero or one (section 3.2.2.3.4).
	std::optional<QualityOfService> maximumQualityOfService;
	std::optional<bool> retainAvailable;
	// Zero is refused (MQTT 5.0 section 3.2.2.3.6).
	std::optional<uint32> maximumPacketSize;
	std::optional<std::string_view> assignedClientIdentifier;
	std::optional<uint16> topicAliasMaximum;
	std::optional<std::string_view> reasonString;
	UserPropertyView userProperties;
	std::optional<bool> wildcardSubscriptionAvailable;
	std::optional<bool> subscriptionIdentifiersAvailable;
	std::optional<bool> sharedSubscriptionAvailable;
	std::optional<uint16> serverKeepAliveSeconds;
	std::optional<std::string_view> responseInformation;
	std::optional<std::string_view> serverReference;
	std::optional<std::string_view> authenticationMethod;
	std::optional<std::span<const uint8>> authenticationData;


	// The Remaining Length: the two bytes of the acknowledge flags and the reason code, then the Property Length and the properties.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = 2U + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header and the packet. A Session Present of 1 with a reason code other than 0x00, a reason code that CONNACK may not
	// carry, and the value rules of Decode are refused with invalidData, and nothing is written.
	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::ConnectAcknowledge, 0U, remainingLength.Value() }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteByte(static_cast<uint8>(sessionPresent ? ConnectAcknowledgeSessionPresentFlag : 0U));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteByte(static_cast<uint8>(reasonCode));
		if (status != ResultStatus::ok) {
			return status;
		}

		return WriteProperties(writer);
	}


	// The body is the acknowledge flags, the reason code, the Property Length and the properties. The rules, with the reason of each:
	//   the flags are 0 (MQTT 2.1.3-1), protocolError otherwise; the reserved bits 7 to 1 of the acknowledge flags are 0 (MQTT-3.2.2-1), protocolError;
	//   the reason code is one that CONNACK may carry (section 3.2.2.2), protocolError otherwise;
	//   a Session Present of 1 needs a reason code of 0x00 (MQTT-3.2.2-6), protocolError otherwise;
	//   a Receive Maximum or a Maximum Packet Size of 0 (sections 3.2.2.3.3, 3.2.2.3.6), protocolError;
	//   a Maximum QoS other than 0 or 1 (section 3.2.2.3.4), protocolError;
	//   a Retain Available, a Wildcard Subscription Available, a Subscription Identifiers Available or a Shared Subscription Available other than
	//   0 or 1 (sections 3.2.2.3.5, 3.2.2.3.11 to 3.2.2.3.13), protocolError;
	//   a property that repeats where it may not (section 2.2.2.2), protocolError.
	// A body shorter than the acknowledge flags, the reason code and the Property Length is a Malformed Packet (invalidData), and so are bytes after
	// the properties.
	static Result<ConnectAcknowledgePacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		Reader reader{ body };
		Result<uint8> acknowledgeFlags = reader.ReadByte();
		if (acknowledgeFlags.IsErr()) {
			return ResultStatus::invalidData;
		}

		Result<uint8> code = reader.ReadByte();
		if (code.IsErr()) {
			return ResultStatus::invalidData;
		}

		if ((acknowledgeFlags.Value() & ConnectAcknowledgeReservedMask) != 0U) {
			return ResultStatus::protocolError;
		}

		if (!IsReasonCodeAllowed(code.Value(), PacketType::ConnectAcknowledge)) {
			return ResultStatus::protocolError;
		}

		bool sessionPresent = (acknowledgeFlags.Value() & ConnectAcknowledgeSessionPresentFlag) != 0U;
		if (sessionPresent && code.Value() != 0U) {
			return ResultStatus::protocolError;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::ConnectAcknowledge), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		if (reader.GetRemaining() != 0U) {
			return ResultStatus::invalidData;
		}

		PropertyReader connectProperties = properties.Value();
		ConnectAcknowledgePacket packet;
		packet.sessionPresent = sessionPresent;
		packet.reasonCode = static_cast<ReasonCode>(code.Value());
		packet.sessionExpiryInterval = connectProperties.FindFourByteInteger(PropertyIdentifier::SessionExpiryInterval);
		packet.receiveMaximum = connectProperties.FindTwoByteInteger(PropertyIdentifier::ReceiveMaximum);
		if (packet.receiveMaximum.has_value() && *packet.receiveMaximum == 0U) {
			return ResultStatus::protocolError;
		}

		std::optional<uint8> maximumQualityOfService = connectProperties.FindByte(PropertyIdentifier::MaximumQualityOfService);
		if (maximumQualityOfService.has_value()) {
			if (*maximumQualityOfService > 1U) {
				return ResultStatus::protocolError;
			}

			packet.maximumQualityOfService = static_cast<QualityOfService>(*maximumQualityOfService);
		}

		Result<std::optional<bool>> retainAvailable = connectProperties.FindFlag(PropertyIdentifier::RetainAvailable);
		Result<std::optional<bool>> wildcardSubscriptionAvailable = connectProperties.FindFlag(PropertyIdentifier::WildcardSubscriptionAvailable);
		Result<std::optional<bool>> subscriptionIdentifiersAvailable = connectProperties.FindFlag(PropertyIdentifier::SubscriptionIdentifierAvailable);
		Result<std::optional<bool>> sharedSubscriptionAvailable = connectProperties.FindFlag(PropertyIdentifier::SharedSubscriptionAvailable);
		if (retainAvailable.IsErr()) {
			return retainAvailable.Error();
		}

		if (wildcardSubscriptionAvailable.IsErr()) {
			return wildcardSubscriptionAvailable.Error();
		}

		if (subscriptionIdentifiersAvailable.IsErr()) {
			return subscriptionIdentifiersAvailable.Error();
		}

		if (sharedSubscriptionAvailable.IsErr()) {
			return sharedSubscriptionAvailable.Error();
		}

		packet.retainAvailable = retainAvailable.Value();
		packet.maximumPacketSize = connectProperties.FindFourByteInteger(PropertyIdentifier::MaximumPacketSize);
		if (packet.maximumPacketSize.has_value() && *packet.maximumPacketSize == 0U) {
			return ResultStatus::protocolError;
		}

		packet.assignedClientIdentifier = connectProperties.FindUtf8String(PropertyIdentifier::AssignedClientIdentifier);
		packet.topicAliasMaximum = connectProperties.FindTwoByteInteger(PropertyIdentifier::TopicAliasMaximum);
		packet.reasonString = connectProperties.FindUtf8String(PropertyIdentifier::ReasonString);
		packet.userProperties = UserPropertyView(connectProperties.GetBlock());
		packet.wildcardSubscriptionAvailable = wildcardSubscriptionAvailable.Value();
		packet.subscriptionIdentifiersAvailable = subscriptionIdentifiersAvailable.Value();
		packet.sharedSubscriptionAvailable = sharedSubscriptionAvailable.Value();
		packet.serverKeepAliveSeconds = connectProperties.FindTwoByteInteger(PropertyIdentifier::ServerKeepAlive);
		packet.responseInformation = connectProperties.FindUtf8String(PropertyIdentifier::ResponseInformation);
		packet.serverReference = connectProperties.FindUtf8String(PropertyIdentifier::ServerReference);
		packet.authenticationMethod = connectProperties.FindUtf8String(PropertyIdentifier::AuthenticationMethod);
		packet.authenticationData = connectProperties.FindBinaryData(PropertyIdentifier::AuthenticationData);
		return packet;
	}


private:
	ResultStatus CheckFields() const {
		if (!IsReasonCodeAllowed(reasonCode, PacketType::ConnectAcknowledge)) {
			return ResultStatus::invalidData;
		}

		if (sessionPresent && reasonCode != ReasonCode::Success) {
			return ResultStatus::invalidData;
		}

		if (receiveMaximum.has_value() && *receiveMaximum == 0U) {
			return ResultStatus::invalidData;
		}

		if (maximumPacketSize.has_value() && *maximumPacketSize == 0U) {
			return ResultStatus::invalidData;
		}

		if (maximumQualityOfService.has_value() && static_cast<uint8>(*maximumQualityOfService) > 1U) {
			return ResultStatus::invalidData;
		}

		if (assignedClientIdentifier.has_value() && !IsValidString(*assignedClientIdentifier)) {
			return ResultStatus::invalidData;
		}

		if (reasonString.has_value() && !IsValidString(*reasonString)) {
			return ResultStatus::invalidData;
		}

		if (responseInformation.has_value() && !IsValidString(*responseInformation)) {
			return ResultStatus::invalidData;
		}

		if (serverReference.has_value() && !IsValidString(*serverReference)) {
			return ResultStatus::invalidData;
		}

		if (authenticationMethod.has_value() && !IsValidString(*authenticationMethod)) {
			return ResultStatus::invalidData;
		}

		if (authenticationData.has_value() && authenticationData->size() > MaxStringBytes) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}


	std::size_t GetPropertiesSize() const {
		std::size_t size = 0U;
		if (sessionExpiryInterval.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (receiveMaximum.has_value()) {
			size += PropertyWriter::GetTwoByteIntegerSize();
		}

		if (maximumQualityOfService.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (retainAvailable.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (maximumPacketSize.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (assignedClientIdentifier.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*assignedClientIdentifier);
		}

		if (topicAliasMaximum.has_value()) {
			size += PropertyWriter::GetTwoByteIntegerSize();
		}

		if (reasonString.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*reasonString);
		}

		size += userProperties.GetSize();
		if (wildcardSubscriptionAvailable.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (subscriptionIdentifiersAvailable.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (sharedSubscriptionAvailable.has_value()) {
			size += PropertyWriter::GetByteSize();
		}

		if (serverKeepAliveSeconds.has_value()) {
			size += PropertyWriter::GetTwoByteIntegerSize();
		}

		if (responseInformation.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*responseInformation);
		}

		if (serverReference.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*serverReference);
		}

		if (authenticationMethod.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*authenticationMethod);
		}

		if (authenticationData.has_value()) {
			size += PropertyWriter::GetBinaryDataSize(*authenticationData);
		}

		return size;
	}


	ResultStatus WriteProperties(Writer& writer) const {
		ResultStatus status = writer.WriteVariableByteInteger(static_cast<uint32>(GetPropertiesSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		PropertyWriter properties{ writer };
		if (sessionExpiryInterval.has_value()) {
			status = properties.WriteFourByteInteger(PropertyIdentifier::SessionExpiryInterval, *sessionExpiryInterval);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (receiveMaximum.has_value()) {
			status = properties.WriteTwoByteInteger(PropertyIdentifier::ReceiveMaximum, *receiveMaximum);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (maximumQualityOfService.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::MaximumQualityOfService, static_cast<uint8>(*maximumQualityOfService));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (retainAvailable.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::RetainAvailable, GetFlagByte(*retainAvailable));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (maximumPacketSize.has_value()) {
			status = properties.WriteFourByteInteger(PropertyIdentifier::MaximumPacketSize, *maximumPacketSize);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (assignedClientIdentifier.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::AssignedClientIdentifier, *assignedClientIdentifier);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (topicAliasMaximum.has_value()) {
			status = properties.WriteTwoByteInteger(PropertyIdentifier::TopicAliasMaximum, *topicAliasMaximum);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (reasonString.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ReasonString, *reasonString);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		status = userProperties.Write(properties);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (wildcardSubscriptionAvailable.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::WildcardSubscriptionAvailable, GetFlagByte(*wildcardSubscriptionAvailable));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (subscriptionIdentifiersAvailable.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::SubscriptionIdentifierAvailable, GetFlagByte(*subscriptionIdentifiersAvailable));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (sharedSubscriptionAvailable.has_value()) {
			status = properties.WriteByte(PropertyIdentifier::SharedSubscriptionAvailable, GetFlagByte(*sharedSubscriptionAvailable));
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (serverKeepAliveSeconds.has_value()) {
			status = properties.WriteTwoByteInteger(PropertyIdentifier::ServerKeepAlive, *serverKeepAliveSeconds);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (responseInformation.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ResponseInformation, *responseInformation);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (serverReference.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ServerReference, *serverReference);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (authenticationMethod.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::AuthenticationMethod, *authenticationMethod);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (authenticationData.has_value()) {
			status = properties.WriteBinaryData(PropertyIdentifier::AuthenticationData, *authenticationData);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}
};


// The DISCONNECT packet, the last packet that either side sends (MQTT 5.0 section 3.14). Its Reason Code and properties may be left out: a
// Remaining Length of 0 means Normal disconnection with no properties, and a Remaining Length of 1 means the Reason Code alone (section 3.14.2.1
// and 3.14.2.2.1). Encode writes the Remaining Length 0 form when the packet has neither, and the full form otherwise.
struct DisconnectPacket {
	ReasonCode reasonCode = ReasonCode::NormalDisconnection;
	std::optional<uint32> sessionExpiryInterval;
	std::optional<std::string_view> serverReference;
	std::optional<std::string_view> reasonString;
	UserPropertyView userProperties;


	// The Remaining Length: 0 for the short form, otherwise the Reason Code, the Property Length and the properties.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsShortForm()) {
			return 0U;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = 1U + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
		return static_cast<uint32>(length);
	}


	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::Disconnect, 0U, remainingLength.Value() }.Encode(writer);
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


	// The flags are reserved and must be 0: other flags are a Malformed Packet (MQTT 3.14.1-1), invalidData. An empty body is Normal disconnection
	// with no properties. A body of one byte is the Reason Code alone. The Reason Code must be one that DISCONNECT may carry (section 3.14.2.1),
	// protocolError otherwise. A property that repeats where it may not is a Protocol Error (section 2.2.2.2).
	static Result<DisconnectPacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::invalidData;
		}

		if (body.empty()) {
			return DisconnectPacket{};
		}

		Reader reader{ body };
		Result<uint8> reason = reader.ReadByte();
		if (reason.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (!IsReasonCodeAllowed(reason.Value(), PacketType::Disconnect)) {
			return ResultStatus::protocolError;
		}

		DisconnectPacket packet;
		packet.reasonCode = static_cast<ReasonCode>(reason.Value());
		if (reader.GetRemaining() == 0U) {
			return packet;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::Disconnect), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		if (reader.GetRemaining() != 0U) {
			return ResultStatus::invalidData;
		}

		PropertyReader readProperties = properties.Value();
		packet.sessionExpiryInterval = readProperties.FindFourByteInteger(PropertyIdentifier::SessionExpiryInterval);
		packet.serverReference = readProperties.FindUtf8String(PropertyIdentifier::ServerReference);
		packet.reasonString = readProperties.FindUtf8String(PropertyIdentifier::ReasonString);
		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		return packet;
	}


private:
	ResultStatus CheckFields() const {
		if (!IsReasonCodeAllowed(reasonCode, PacketType::Disconnect)) {
			return ResultStatus::invalidData;
		}

		if (serverReference.has_value() && !IsValidString(*serverReference)) {
			return ResultStatus::invalidData;
		}

		if (reasonString.has_value() && !IsValidString(*reasonString)) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	bool IsShortForm() const {
		return reasonCode == ReasonCode::NormalDisconnection && GetPropertiesSize() == 0U;
	}


	std::size_t GetPropertiesSize() const {
		std::size_t size = userProperties.GetSize();
		if (sessionExpiryInterval.has_value()) {
			size += PropertyWriter::GetFourByteIntegerSize();
		}

		if (serverReference.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*serverReference);
		}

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
		if (sessionExpiryInterval.has_value()) {
			status = properties.WriteFourByteInteger(PropertyIdentifier::SessionExpiryInterval, *sessionExpiryInterval);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (serverReference.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ServerReference, *serverReference);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (reasonString.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ReasonString, *reasonString);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return userProperties.Write(properties);
	}
};


// The AUTH packet of MQTT 5.0 (section 3.15), which carries the steps of an enhanced authentication. Its Reason Code is 0x00 (Success), 0x18
// (Continue authentication) or 0x19 (Re-authenticate). A Remaining Length of 0 is Success with no properties (section 3.15.2.1), but a Remaining
// Length of 1 is not a form of the packet: the spec lets the Reason Code and the Property Length be left out only when the Reason Code is 0x00
// and there are no properties, so a single byte cannot be a Reason Code with no Property Length.
struct AuthenticationPacket {
	ReasonCode reasonCode = ReasonCode::Success;
	std::optional<std::string_view> authenticationMethod;
	std::optional<std::span<const uint8>> authenticationData;
	std::optional<std::string_view> reasonString;
	UserPropertyView userProperties;


	// The Remaining Length: 0 for the short form, otherwise the Reason Code, the Property Length and the properties.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsShortForm()) {
			return 0U;
		}

		std::size_t propertiesSize = GetPropertiesSize();
		if (propertiesSize > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		std::size_t length = 1U + Writer::GetVariableByteSize(static_cast<uint32>(propertiesSize)) + propertiesSize;
		return static_cast<uint32>(length);
	}


	ResultStatus Encode(Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength();
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = FixedHeader{ PacketType::Authenticate, 0U, remainingLength.Value() }.Encode(writer);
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


	// The flags are reserved and must be 0: other flags are a Malformed Packet (MQTT 3.15.1-1), invalidData. An empty body is Success with no
	// properties (section 3.15.2.1). A body of one byte is invalidData, as the note above says. The Reason Code must be one that AUTH may carry
	// (section 3.15.2.1), protocolError otherwise. A property that repeats where it may not is a Protocol Error (section 2.2.2.2).
	static Result<AuthenticationPacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::invalidData;
		}

		if (body.empty()) {
			return AuthenticationPacket{};
		}

		Reader reader{ body };
		Result<uint8> reason = reader.ReadByte();
		if (reason.IsErr()) {
			return ResultStatus::invalidData;
		}

		if (reader.GetRemaining() == 0U) {
			return ResultStatus::invalidData;
		}

		if (!IsReasonCodeAllowed(reason.Value(), PacketType::Authenticate)) {
			return ResultStatus::protocolError;
		}

		Result<PropertyReader> properties = PropertyReader::Read(PacketBit(PacketType::Authenticate), reader);
		if (properties.IsErr()) {
			return properties.Error();
		}

		if (reader.GetRemaining() != 0U) {
			return ResultStatus::invalidData;
		}

		PropertyReader readProperties = properties.Value();
		AuthenticationPacket packet;
		packet.reasonCode = static_cast<ReasonCode>(reason.Value());
		packet.authenticationMethod = readProperties.FindUtf8String(PropertyIdentifier::AuthenticationMethod);
		packet.authenticationData = readProperties.FindBinaryData(PropertyIdentifier::AuthenticationData);
		packet.reasonString = readProperties.FindUtf8String(PropertyIdentifier::ReasonString);
		packet.userProperties = UserPropertyView(readProperties.GetBlock());
		return packet;
	}


private:
	ResultStatus CheckFields() const {
		if (!IsReasonCodeAllowed(reasonCode, PacketType::Authenticate)) {
			return ResultStatus::invalidData;
		}

		if (authenticationMethod.has_value() && !IsValidString(*authenticationMethod)) {
			return ResultStatus::invalidData;
		}

		if (authenticationData.has_value() && authenticationData->size() > MaxStringBytes) {
			return ResultStatus::outOfRange;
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
		if (authenticationMethod.has_value()) {
			size += PropertyWriter::GetUtf8StringSize(*authenticationMethod);
		}

		if (authenticationData.has_value()) {
			size += PropertyWriter::GetBinaryDataSize(*authenticationData);
		}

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
		if (authenticationMethod.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::AuthenticationMethod, *authenticationMethod);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (authenticationData.has_value()) {
			status = properties.WriteBinaryData(PropertyIdentifier::AuthenticationData, *authenticationData);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		if (reasonString.has_value()) {
			status = properties.WriteUtf8String(PropertyIdentifier::ReasonString, *reasonString);
			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return userProperties.Write(properties);
	}
};


// The PINGREQ packet (MQTT 5.0 section 3.12). It has no variable header and no payload, and its flags are reserved and must be 0. MQTT 5.0 leaves
// it unchanged from MQTT 3.1.1, so this is a copy of the MQTT 3.1.1 packet without the protocol version.
struct PingRequestPacket {
	ResultStatus Encode(Writer& writer) const {
		if (writer.GetFreeSize() < FixedHeader::GetEncodedSize(0U)) {
			return ResultStatus::bufferOverflow;
		}

		return FixedHeader{ PacketType::PingRequest, 0U, 0U }.Encode(writer);
	}


	// The flags must be 0 (MQTT 2.1.3-1), and the body must be empty: bytes after the fixed header return invalidData.
	static Result<PingRequestPacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		if (!body.empty()) {
			return ResultStatus::invalidData;
		}

		return PingRequestPacket{};
	}
};


// The PINGRESP packet (MQTT 5.0 section 3.13), the copy of the MQTT 3.1.1 packet without the protocol version, as PINGREQ is.
struct PingResponsePacket {
	ResultStatus Encode(Writer& writer) const {
		if (writer.GetFreeSize() < FixedHeader::GetEncodedSize(0U)) {
			return ResultStatus::bufferOverflow;
		}

		return FixedHeader{ PacketType::PingResponse, 0U, 0U }.Encode(writer);
	}


	// The flags must be 0 (MQTT 2.1.3-1), and the body must be empty: bytes after the fixed header return invalidData.
	static Result<PingResponsePacket> Decode(uint8 flags, std::span<const uint8> body) {
		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		if (!body.empty()) {
			return ResultStatus::invalidData;
		}

		return PingResponsePacket{};
	}
};


}
