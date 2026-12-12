#pragma once
// The PUBLISH, PUBACK, PUBREC, PUBREL and PUBCOMP packets of MQTT 3.1.1 (sections 3.3 to 3.7), with the rules of those sections that
// MUST hold, and the Packet Identifier rule of section 2.3.1. PublishPacket carries an Application Message. PublishResponsePacket is one
// struct for the four acknowledgements, and its type field says which one it is. Each packet has GetRemainingLength, Encode and Decode,
// with the contract of ConnectPacket.h: Encode checks the fields first, then the whole packet against the room left in the Writer, and
// writes nothing when either check fails. A body that does not have the layout of its packet returns invalidData, and a body that parses
// but breaks a MUST returns protocolError. A Version5 argument returns notSupported until MQTT 5.0 is added.
// EncodeHead writes the fixed header and the variable header of a PUBLISH, but not the payload. The Remaining Length still counts the
// payload, so the caller sends the payload bytes after the head, and a large payload does not have to be copied into the packet buffer.
// The fields of a decoded PUBLISH are views into the body, which must outlive the packet.
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>


namespace Mqtt {


// The bits of the PUBLISH flags (MQTT 3.1.1 section 3.3.1): DUP is bit 3, QoS is bits 2 and 1, and RETAIN is bit 0.
inline constexpr uint8 PublishFlagsMask = 0x0FU;
inline constexpr uint8 PublishDuplicateFlag = 0x08U;
inline constexpr uint8 PublishQosMask = 0x06U;
inline constexpr uint8 PublishQosShift = 1U;
inline constexpr uint8 PublishRetainFlag = 0x01U;

// The highest QoS value that the spec allows. A PUBLISH with both QoS bits set is refused (MQTT 3.1.1 section 3.3.1.2, MQTT-3.3.1-4).
inline constexpr uint8 HighestPublishQos = 2U;

// The Packet Identifier field, two bytes (MQTT 3.1.1 section 2.3.1). PUBLISH carries it only at QoS 1 and 2 (section 3.3.2.2).
inline constexpr uint32 PublishPacketIdentifierLength = 2U;

// The Remaining Length of PUBACK, PUBREC, PUBREL and PUBCOMP: the variable header is the Packet Identifier, and there is no payload
// (MQTT 3.1.1 sections 3.4.1 to 3.7.1 and 3.4.2 to 3.7.2).
inline constexpr uint32 PublishResponseRemainingLength = 2U;

// The flags of PUBREL, 0010 (MQTT 3.1.1 section 3.6.1). The other three responses take 0000.
inline constexpr uint8 PublishReleaseFlags = 0x02U;


// The PUBLISH packet, which carries an Application Message from one side to the other (MQTT 3.1.1 section 3.3). The topic is a Topic
// Name. The payload is the rest of the packet after the variable header, and it may be empty (section 3.3.3). The packet identifier is
// used only when the quality is above AtMostOnce; at QoS 0 Decode sets it to 0, and Encode does not write it.
struct PublishPacket {
	std::string_view topic;
	std::span<const uint8> payload;
	QualityOfService quality = QualityOfService::AtMostOnce;
	bool retain = false;
	bool duplicate = false;
	uint16 packetIdentifier = 0U;


	// The variable header (the Topic Name, then the Packet Identifier at QoS 1 and 2) and the payload. The fields are checked first, and a
	// field that is not allowed returns invalidData, or notSupported for Version5. A length above MaxVariableByteInteger returns outOfRange.
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		ResultStatus status = CheckFields(version);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t length = GetVariableHeaderLength() + payload.size();
		if (length > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		return static_cast<uint32>(length);
	}


	// Writes the fixed header, the variable header and the payload. It returns bufferOverflow and writes nothing when the packet does not
	// fit in the rest of the buffer; the other refusals are those of GetRemainingLength.
	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength(version);
		if (remainingLength.IsErr()) {
			return remainingLength.Error();
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(remainingLength.Value()) + remainingLength.Value();
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = EncodeHead(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteBytes(payload);
	}


	// Writes the fixed header and the variable header, and not the payload. The Remaining Length in the fixed header still counts the
	// payload, so the caller must write exactly payload.size() bytes after the head, to get the bytes that Encode gives. The head is
	// checked against the room left in the Writer, and it writes nothing when it does not fit (bufferOverflow).
	ResultStatus EncodeHead(ProtocolVersion version, Writer& writer) const {
		Result<uint32> remainingLength = GetRemainingLength(version);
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
			return writer.WriteTwoByteInteger(packetIdentifier);
		}

		return ResultStatus::ok;
	}


	// Reads the body of a PUBLISH packet. The flags are the low nibble of the fixed header: DUP, QoS and RETAIN. Bits above the nibble
	// return invalidData. The rules that the flags and the variable header must keep are the ones of MQTT 3.1.1 section 3.3, as the
	// comment at each check gives. The payload is the rest of the body, and it may be empty.
	static Result<PublishPacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags > PublishFlagsMask) {
			return ResultStatus::invalidData;
		}

		uint8 qosValue = static_cast<uint8>((flags & PublishQosMask) >> PublishQosShift);

		// MQTT 3.3.1.2, MQTT-3.3.1-4: a PUBLISH with both QoS bits set to 1 is not allowed, and the receiver closes the connection.
		if (qosValue > HighestPublishQos) {
			return ResultStatus::protocolError;
		}

		PublishPacket packet;
		packet.quality = static_cast<QualityOfService>(qosValue);
		packet.duplicate = (flags & PublishDuplicateFlag) != 0U;
		packet.retain = (flags & PublishRetainFlag) != 0U;

		// MQTT 3.3.1.1, MQTT-3.3.1-2: the DUP flag must be 0 for every QoS 0 message.
		if (packet.duplicate && packet.quality == QualityOfService::AtMostOnce) {
			return ResultStatus::protocolError;
		}

		Reader reader{ body };
		Result<std::string_view> topicName = reader.ReadString();
		if (topicName.IsErr()) {
			return ResultStatus::invalidData;
		}

		// MQTT 3.3.2.1, MQTT-3.3.2-2: the Topic Name has no wildcard. MQTT-4.7.3-1: it is at least one character long.
		if (!Topic::IsValidName(topicName.Value())) {
			return ResultStatus::protocolError;
		}

		packet.topic = topicName.Value();
		if (packet.quality != QualityOfService::AtMostOnce) {
			Result<uint16> identifier = reader.ReadTwoByteInteger();
			if (identifier.IsErr()) {
				return ResultStatus::invalidData;
			}

			// MQTT 2.3.1, MQTT-2.3.1-1: a PUBLISH with QoS above 0 carries a non-zero Packet Identifier.
			if (identifier.Value() == 0U) {
				return ResultStatus::protocolError;
			}

			packet.packetIdentifier = identifier.Value();
		}

		packet.payload = body.last(reader.GetRemaining());
		return packet;
	}


private:
	// The fields that the spec does not allow are refused here, before anything is written, and Version5 is refused with notSupported.
	ResultStatus CheckFields(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		// MQTT 3.3.1.2, MQTT-3.3.1-4: the QoS value must be 0, 1 or 2.
		if (static_cast<uint8>(quality) > HighestPublishQos) {
			return ResultStatus::invalidData;
		}

		// MQTT 3.3.1.1, MQTT-3.3.1-2: the DUP flag must be 0 for every QoS 0 message.
		if (duplicate && quality == QualityOfService::AtMostOnce) {
			return ResultStatus::invalidData;
		}

		// MQTT 3.3.2.1, MQTT-3.3.2-1 and 3.3.2-2: a UTF-8 Topic Name with no wildcard. MQTT-4.7.3-1: at least one character.
		if (!Topic::IsValidName(topic)) {
			return ResultStatus::invalidData;
		}

		// MQTT 2.3.1, MQTT-2.3.1-1: a PUBLISH with QoS above 0 carries a non-zero Packet Identifier.
		if (quality != QualityOfService::AtMostOnce && packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	// The variable header: the Topic Name with its length, then the Packet Identifier when the QoS is above 0.
	std::size_t GetVariableHeaderLength() const {
		std::size_t length = 2U + topic.size();
		if (quality != QualityOfService::AtMostOnce) {
			length += PublishPacketIdentifierLength;
		}

		return length;
	}


	// The low nibble of the first byte: DUP in bit 3, QoS in bits 2 and 1, RETAIN in bit 0 (MQTT 3.1.1 section 3.3.1).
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


// The PUBACK, PUBREC, PUBREL and PUBCOMP packets, which answer a PUBLISH at QoS 1 and 2 (MQTT 3.1.1 sections 3.4 to 3.7). Each one has
// only a Packet Identifier, which is the one of the PUBLISH that it answers. The type field says which of the four packets it is. The
// flags of each type are the table of section 2.2.2: PUBREL takes 0010, and the others take 0000. MQTT 5.0 adds a reason code and
// properties to these packets, and those fields are not part of this struct yet.
struct PublishResponsePacket {
	PacketType type = PacketType::PublishAcknowledge;
	uint16 packetIdentifier = 0U;


	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		ResultStatus status = CheckFields(version);
		if (status != ResultStatus::ok) {
			return status;
		}

		return PublishResponseRemainingLength;
	}


	// Writes the fixed header and the Packet Identifier. A type that is not one of the four, and a Packet Identifier of 0, return
	// invalidData and write nothing. A buffer that is too small returns bufferOverflow and writes nothing.
	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		ResultStatus status = CheckFields(version);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(PublishResponseRemainingLength) + PublishResponseRemainingLength;
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		status = FixedHeader{ type, GetRequiredFlags(type), PublishResponseRemainingLength }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteTwoByteInteger(packetIdentifier);
	}


	// The body is the Packet Identifier, exactly two bytes (MQTT 3.1.1 sections 3.4.1 to 3.7.1). The type must be one of the four, and
	// the flags must be the ones of that type (MQTT 3.1.1 section 2.2.2, MQTT-3.6.1-1 for PUBREL): otherwise the call returns
	// invalidData or protocolError. A body of any other length returns invalidData. A Packet Identifier of 0 returns protocolError
	// (MQTT 2.3.1, MQTT-2.3.1-1).
	static Result<PublishResponsePacket> Decode(ProtocolVersion version, PacketType packetType, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (!IsResponseType(packetType)) {
			return ResultStatus::invalidData;
		}

		if (flags != GetRequiredFlags(packetType)) {
			return ResultStatus::protocolError;
		}

		if (body.size() != PublishResponseRemainingLength) {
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

		return PublishResponsePacket{ packetType, identifier.Value() };
	}


private:
	// The type must be one of the four responses, the version must not be Version5, and a Packet Identifier of 0 is refused.
	ResultStatus CheckFields(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (!IsResponseType(type)) {
			return ResultStatus::invalidData;
		}

		// MQTT 2.3.1, MQTT-2.3.1-1: the Packet Identifier is non-zero.
		if (packetIdentifier == 0U) {
			return ResultStatus::invalidData;
		}

		return ResultStatus::ok;
	}


	static bool IsResponseType(PacketType responseType) {
		return responseType == PacketType::PublishAcknowledge || responseType == PacketType::PublishReceived ||
			responseType == PacketType::PublishRelease || responseType == PacketType::PublishComplete;
	}


	// PUBREL takes 0010 and the other three take 0000 (MQTT 3.1.1 section 2.2.2, sections 3.4.1 to 3.7.1).
	static uint8 GetRequiredFlags(PacketType responseType) {
		if (responseType == PacketType::PublishRelease) {
			return PublishReleaseFlags;
		}

		return 0U;
	}
};


}
