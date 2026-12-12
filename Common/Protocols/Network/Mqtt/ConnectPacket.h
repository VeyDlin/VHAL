#pragma once
// The CONNECT, CONNACK, PINGREQ, PINGRESP and DISCONNECT packets of MQTT 3.1.1 (sections 3.1, 3.2, 3.12, 3.13 and 3.14), with the rules of
// those sections that MUST hold. Each packet has GetRemainingLength, Encode and Decode. Encode checks the fields first, then the whole
// packet against the room left in the Writer, and writes nothing when either check fails. Decode takes the flags of the fixed header and
// the body, which is the Remaining Length bytes after the fixed header. A body that does not have the layout of its packet returns
// invalidData, and a body that parses but breaks a MUST returns protocolError. CONNECT carries its own protocol level, so its methods take
// no ProtocolVersion; the other packets take one. The client identifier policy of MQTT 3.1.3.1 (its length, its characters, and a zero-byte
// identifier with clean session off) belongs to the broker. Decode checks only that the identifier is a valid UTF-8 string (MQTT 3.1.1
// section 1.5.3).
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt {


// The protocol name, two bytes of length then "MQTT" (MQTT 3.1.1 section 3.1.2.1).
inline constexpr std::string_view ProtocolName = "MQTT";

// The variable header of CONNECT: the protocol name with its length (6 bytes), the protocol level, the connect flags and the keep alive.
inline constexpr uint32 ConnectVariableHeaderLength = 10U;

// The variable header of CONNACK: the connect acknowledge flags and the connect return code (MQTT 3.1.1 section 3.2.2).
inline constexpr uint32 ConnectAcknowledgeLength = 2U;

// The highest connect return code of MQTT 3.1.1 (MQTT 3.1.1 section 3.2.2.3, Table 3.1). Codes 6 to 255 are reserved.
inline constexpr uint8 HighestConnectReturnCode = 5U;

// The bits of the connect flags (MQTT 3.1.2.3). Bits 3 and 4 hold the Will QoS, so they are a mask and a shift.
inline constexpr uint8 ConnectReservedFlag = 0x01U;
inline constexpr uint8 ConnectCleanSessionFlag = 0x02U;
inline constexpr uint8 ConnectWillFlag = 0x04U;
inline constexpr uint8 ConnectWillQosMask = 0x18U;
inline constexpr uint8 ConnectWillQosShift = 3U;
inline constexpr uint8 ConnectWillRetainFlag = 0x20U;
inline constexpr uint8 ConnectPasswordFlag = 0x40U;
inline constexpr uint8 ConnectUserNameFlag = 0x80U;

// The Will QoS field of the connect flags that the spec does not allow (MQTT 3.1.2.6, MQTT-3.1.2-14).
inline constexpr uint8 InvalidWillQos = 3U;

// The bits of the connect acknowledge flags (MQTT 3.2.2.2): bit 0 is Session Present, and bits 7 to 1 are reserved.
inline constexpr uint8 ConnectAcknowledgeSessionPresentFlag = 0x01U;
inline constexpr uint8 ConnectAcknowledgeReservedMask = 0xFEU;


// The Connect Return codes of MQTT 3.1.1 (section 3.2.2.3, Table 3.1).
enum class ConnectReturnCode : uint8 {
	Accepted = 0,
	UnacceptableProtocolVersion = 1,
	IdentifierRejected = 2,
	ServerUnavailable = 3,
	BadUserNameOrPassword = 4,
	NotAuthorized = 5
};


// The Will of a CONNECT packet (MQTT 3.1.2.5 to 3.1.2.7, 3.1.3.2 and 3.1.3.3): the message that the server publishes when the network
// connection closes without a DISCONNECT. The topic is a Topic Name.
struct Will {
	std::string_view topic;
	std::span<const uint8> message;
	QualityOfService quality = QualityOfService::AtMostOnce;
	bool retain = false;
};


// The CONNECT packet, the first packet that a client sends (MQTT 3.1.1 section 3.1). Decode sets the version to Version311, because
// the protocol level of MQTT 3.1.1 is the only one this part reads. Encode refuses Version5 with notSupported.
struct ConnectPacket {
	ProtocolVersion version = ProtocolVersion::Version311;

	// The Clean Session flag (MQTT 3.1.2.4). MQTT 5.0 gives this bit the name Clean Start.
	bool cleanSession = true;
	uint16 keepAliveSeconds = 0U;
	std::string_view clientIdentifier;
	std::optional<Will> will;
	std::optional<std::string_view> userName;
	std::optional<std::span<const uint8>> password;


	// The variable header of ten bytes, then the payload (MQTT 3.1.2 and 3.1.3). The fields are checked first: a field that is not
	// allowed returns invalidData or outOfRange, and a version of Version5 returns notSupported. A length above MaxVariableByteInteger
	// returns outOfRange.
	Result<uint32> GetRemainingLength() const {
		ResultStatus status = CheckFields();
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t length = ConnectVariableHeaderLength + 2U + clientIdentifier.size();
		if (will.has_value()) {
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

		status = writer.WriteByte(static_cast<uint8>(ProtocolVersion::Version311));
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

		status = writer.WriteString(clientIdentifier);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (will.has_value()) {
			status = writer.WriteString(will->topic);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = writer.WriteBinary(will->message);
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


	// Reads the body of a CONNECT packet. The flags are the fixed header flags, which must be 0 (MQTT 3.1.1 section 2.2.2). The protocol
	// name must be "MQTT": another name returns protocolError (MQTT 3.1.2.1). A level that the server does not support returns
	// notSupported, so that the broker can answer with the unacceptable protocol level code (MQTT 3.1.2.2, MQTT-3.1.2-2). The connect
	// flags and the payload follow the rules of MQTT 3.1.2 and 3.1.3, as the comment at each check gives. The fields are views into the body.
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

		if (level.Value() != static_cast<uint8>(ProtocolVersion::Version311)) {
			return ResultStatus::notSupported;
		}

		Result<uint8> connectFlags = reader.ReadByte();
		if (connectFlags.IsErr()) {
			return ResultStatus::invalidData;
		}

		uint8 flagBits = connectFlags.Value();

		// MQTT 3.1.2.3, MQTT-3.1.2-3: the reserved bit must be 0.
		if ((flagBits & ConnectReservedFlag) != 0U) {
			return ResultStatus::protocolError;
		}

		bool willFlag = (flagBits & ConnectWillFlag) != 0U;
		bool willRetain = (flagBits & ConnectWillRetainFlag) != 0U;
		bool userNameFlag = (flagBits & ConnectUserNameFlag) != 0U;
		bool passwordFlag = (flagBits & ConnectPasswordFlag) != 0U;
		uint8 willQos = static_cast<uint8>((flagBits & ConnectWillQosMask) >> ConnectWillQosShift);

		// MQTT 3.1.2.5 and 3.1.2.6, MQTT-3.1.2-11, MQTT-3.1.2-13: without a Will, the Will QoS and the Will Retain are 0.
		if (!willFlag && (willQos != 0U || willRetain)) {
			return ResultStatus::protocolError;
		}

		// MQTT 3.1.2.6, MQTT-3.1.2-14: with a Will, the Will QoS must not be 3.
		if (willFlag && willQos == InvalidWillQos) {
			return ResultStatus::protocolError;
		}

		// MQTT 3.1.2.9, MQTT-3.1.2-22: without a User Name, the Password Flag must be 0.
		if (passwordFlag && !userNameFlag) {
			return ResultStatus::protocolError;
		}

		Result<uint16> keepAlive = reader.ReadTwoByteInteger();
		if (keepAlive.IsErr()) {
			return ResultStatus::invalidData;
		}

		ConnectPacket packet;
		packet.version = ProtocolVersion::Version311;
		packet.cleanSession = (flagBits & ConnectCleanSessionFlag) != 0U;
		packet.keepAliveSeconds = keepAlive.Value();

		Result<std::string_view> clientIdentifier = reader.ReadString();
		if (clientIdentifier.IsErr()) {
			return ResultStatus::invalidData;
		}

		packet.clientIdentifier = clientIdentifier.Value();

		if (willFlag) {
			Result<std::string_view> willTopic = reader.ReadString();
			if (willTopic.IsErr()) {
				return ResultStatus::invalidData;
			}

			// MQTT 3.1.3.2: the Will Topic is a Topic Name, which has no wildcard (MQTT 3.1.3-10, 4.7.1).
			if (!Topic::IsValidName(willTopic.Value())) {
				return ResultStatus::protocolError;
			}

			Result<std::span<const uint8>> willMessage = reader.ReadBinary();
			if (willMessage.IsErr()) {
				return ResultStatus::invalidData;
			}

			packet.will = Will{ willTopic.Value(), willMessage.Value(), static_cast<QualityOfService>(willQos), willRetain };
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

		// The payload is the last field of the packet, so bytes after it are malformed.
		if (reader.GetRemaining() != 0U) {
			return ResultStatus::invalidData;
		}

		return packet;
	}


private:
	// The fields that the spec does not allow are refused here, before anything is written, and Version5 is refused with notSupported.
	// A Will Topic must be a Topic Name (MQTT 3.1.3.2), and a Password needs a User Name (MQTT 3.1.2.9, MQTT-3.1.2-22). The strings
	// must be valid UTF-8 strings (MQTT 3.1.1 section 1.5.3), and the binary data must fit its two-byte length (MQTT 3.1.3.3, 3.1.3.5).
	ResultStatus CheckFields() const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (!IsValidString(clientIdentifier)) {
			return ResultStatus::invalidData;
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
		}

		if (userName.has_value() && !IsValidString(*userName)) {
			return ResultStatus::invalidData;
		}

		if (password.has_value()) {
			if (!userName.has_value()) {
				return ResultStatus::invalidData;
			}

			if (password->size() > MaxStringBytes) {
				return ResultStatus::outOfRange;
			}
		}

		return ResultStatus::ok;
	}


	// The connect flags byte (MQTT 3.1.2.3). The Will QoS takes bits 3 and 4, and the other bits are set from the optional fields.
	uint8 GetConnectFlags() const {
		uint8 flags = 0U;
		if (cleanSession) {
			flags = static_cast<uint8>(flags | ConnectCleanSessionFlag);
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
};


// The CONNACK packet, the server's answer to CONNECT (MQTT 3.1.1 section 3.2). The code is the Connect Return code of section 3.2.2.3
// kept as a raw byte, because MQTT 5.0 gives the same byte reason codes. Encode refuses a code above HighestConnectReturnCode.
struct ConnectAcknowledgePacket {
	bool sessionPresent = false;
	uint8 code = 0U;


	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		ResultStatus status = CheckFields(version);
		if (status != ResultStatus::ok) {
			return status;
		}

		return ConnectAcknowledgeLength;
	}


	// Writes the fixed header and the two bytes. A Session Present of 1 with a non-zero code is refused (MQTT 3.2.2.2, MQTT-3.2.2-4).
	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		ResultStatus status = CheckFields(version);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t packetSize = FixedHeader::GetEncodedSize(ConnectAcknowledgeLength) + ConnectAcknowledgeLength;
		if (writer.GetFreeSize() < packetSize) {
			return ResultStatus::bufferOverflow;
		}

		status = FixedHeader{ PacketType::ConnectAcknowledge, 0U, ConnectAcknowledgeLength }.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = writer.WriteByte(static_cast<uint8>(sessionPresent ? ConnectAcknowledgeSessionPresentFlag : 0U));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteByte(code);
	}


	// The body is the acknowledge flags and the return code. The flags must be 0 (MQTT 3.1.1 section 2.2.2). Bits 7 to 1 of the acknowledge
	// flags are reserved and must be 0 (MQTT 3.2.2). A Session Present of 1 with a non-zero code returns protocolError (MQTT 3.2.2.2,
	// MQTT-3.2.2-4). A body that is not two bytes returns invalidData. Codes above 5 are reserved, and Decode keeps them as raw bytes.
	static Result<ConnectAcknowledgePacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		if (body.size() != ConnectAcknowledgeLength) {
			return ResultStatus::invalidData;
		}

		uint8 acknowledgeFlags = body[0];
		uint8 returnCode = body[1];
		if ((acknowledgeFlags & ConnectAcknowledgeReservedMask) != 0U) {
			return ResultStatus::protocolError;
		}

		bool sessionPresent = (acknowledgeFlags & ConnectAcknowledgeSessionPresentFlag) != 0U;
		if (sessionPresent && returnCode != 0U) {
			return ResultStatus::protocolError;
		}

		return ConnectAcknowledgePacket{ sessionPresent, returnCode };
	}


private:
	ResultStatus CheckFields(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (sessionPresent && code != 0U) {
			return ResultStatus::invalidData;
		}

		if (code > HighestConnectReturnCode) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}
};


// The PINGREQ packet, which the client sends to keep the connection open (MQTT 3.1.1 section 3.12). It has no variable header and no payload.
struct PingRequestPacket {
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		return 0U;
	}


	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (writer.GetFreeSize() < FixedHeader::GetEncodedSize(0U)) {
			return ResultStatus::bufferOverflow;
		}

		return FixedHeader{ PacketType::PingRequest, 0U, 0U }.Encode(writer);
	}


	// The flags must be 0 (MQTT 3.12.1, MQTT 2.2.2), and the body must be empty: bytes after the fixed header return invalidData.
	static Result<PingRequestPacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		if (!body.empty()) {
			return ResultStatus::invalidData;
		}

		return PingRequestPacket{};
	}
};


// The PINGRESP packet, which the server sends in answer to a PINGREQ (MQTT 3.1.1 section 3.13). It has no variable header and no payload.
struct PingResponsePacket {
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		return 0U;
	}


	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (writer.GetFreeSize() < FixedHeader::GetEncodedSize(0U)) {
			return ResultStatus::bufferOverflow;
		}

		return FixedHeader{ PacketType::PingResponse, 0U, 0U }.Encode(writer);
	}


	// The flags must be 0 (MQTT 3.13.1, MQTT 2.2.2), and the body must be empty: bytes after the fixed header return invalidData.
	static Result<PingResponsePacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		if (!body.empty()) {
			return ResultStatus::invalidData;
		}

		return PingResponsePacket{};
	}
};


// The DISCONNECT packet, the last packet that a client sends (MQTT 3.1.1 section 3.14). It has no variable header and no payload in MQTT
// 3.1.1. The flags are reserved and must be 0 (MQTT 3.14.1-1).
struct DisconnectPacket {
	Result<uint32> GetRemainingLength(ProtocolVersion version) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		return 0U;
	}


	ResultStatus Encode(ProtocolVersion version, Writer& writer) const {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (writer.GetFreeSize() < FixedHeader::GetEncodedSize(0U)) {
			return ResultStatus::bufferOverflow;
		}

		return FixedHeader{ PacketType::Disconnect, 0U, 0U }.Encode(writer);
	}


	// The flags must be 0 (MQTT 3.14.1, MQTT-3.14.1-1), and the body must be empty: bytes after the fixed header return invalidData.
	static Result<DisconnectPacket> Decode(ProtocolVersion version, uint8 flags, std::span<const uint8> body) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (flags != 0U) {
			return ResultStatus::protocolError;
		}

		if (!body.empty()) {
			return ResultStatus::invalidData;
		}

		return DisconnectPacket{};
	}
};


}
