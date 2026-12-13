#pragma once
// The types that every MQTT packet shares: the protocol versions, the Control Packet types, the Quality of Service levels, and the
// fixed header that starts each packet (MQTT 3.1.1 section 2.2, MQTT 5.0 section 2.1). The packet structs are in ConnectPacket.h.
// Their fields are views into the buffer that the caller gave them, not copies, so that buffer must outlive the struct. A Decode
// takes the body of a packet, the Remaining Length bytes after the fixed header. An Encode writes into a Writer, and when the packet
// does not fit in the rest of the buffer it writes nothing. Until MQTT 5.0 is added, every Decode and Encode that takes a
// ProtocolVersion returns notSupported for Version5.
#include <Protocols/Network/Mqtt/Data.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>


namespace Mqtt {


// The protocol level byte of the CONNECT packet (MQTT 3.1.1 section 3.1.2.2, MQTT 5.0 section 3.1.2.2).
enum class ProtocolVersion : uint8 {
	Version311 = 4,
	Version5 = 5
};


// The Control Packet types, as the value of the top four bits of the fixed header (MQTT 3.1.1 section 2.2.1, Table 2.1). Types 0 and
// 15 are reserved in MQTT 3.1.1; type 15 is AUTH, which MQTT 5.0 adds.
enum class PacketType : uint8 {
	Connect = 1,
	ConnectAcknowledge = 2,
	Publish = 3,
	PublishAcknowledge = 4,
	PublishReceived = 5,
	PublishRelease = 6,
	PublishComplete = 7,
	Subscribe = 8,
	SubscribeAcknowledge = 9,
	Unsubscribe = 10,
	UnsubscribeAcknowledge = 11,
	PingRequest = 12,
	PingResponse = 13,
	Disconnect = 14,
	Authenticate = 15
};


// The Quality of Service levels of a message (MQTT 3.1.1 section 4.3, MQTT 5.0 section 4.3).
enum class QualityOfService : uint8 {
	AtMostOnce = 0,
	AtLeastOnce = 1,
	ExactlyOnce = 2
};


// The fixed header that starts every packet: the packet type and its flags in the first byte, then the Remaining Length (MQTT 3.1.1
// section 2.2, MQTT 5.0 section 2.1). The flags of each type must have the value that the flags table gives (MQTT 3.1.1 section 2.2.2).
// The flags of PUBLISH are not checked here: the PUBLISH decoder checks them (MQTT 3.1.1 section 3.3.1). A type that is reserved, or
// flags that differ from the table, break a protocol rule and return protocolError.
struct FixedHeader {
	PacketType type = PacketType::Connect;
	uint8 flags = 0U;
	uint32 remainingLength = 0U;


	// The first byte of the fixed header is the type in its top four bits and the flags in its bottom four bits. Type 0 is reserved
	// (MQTT 3.1.1 section 2.2.1). Type 15 is AUTH, which MQTT 3.1.1 does not have. The flags of every other type must match the flags
	// table (MQTT 3.1.1 section 2.2.2). A remaining length above MaxVariableByteInteger returns outOfRange.
	static Result<FixedHeader> Decode(ProtocolVersion version, uint8 firstByte, uint32 remainingLength) {
		if (version == ProtocolVersion::Version5) {
			return ResultStatus::notSupported;
		}

		if (remainingLength > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		uint8 typeValue = static_cast<uint8>(firstByte >> 4U);
		uint8 flags = static_cast<uint8>(firstByte & 0x0FU);
		if (typeValue == 0U) {
			return ResultStatus::protocolError;
		}

		if (typeValue == 15U) {
			return ResultStatus::protocolError;
		}

		PacketType type = static_cast<PacketType>(typeValue);
		if (!IsValidFlags(type, flags)) {
			return ResultStatus::protocolError;
		}

		return FixedHeader{ type, flags, remainingLength };
	}


	// The fixed header of MQTT 5.0 (sections 2.1.2 and 2.1.3): the types and flags of MQTT 3.1.1, with type 15 (AUTH, section 3.15) allowed at flags
	// 0. A bad type or flags, and a Remaining Length above MaxVariableByteInteger, are refused as Decode refuses them, with invalidData for the
	// first two (MQTT 5.0 section 2.1.3, a Malformed Packet) and outOfRange for the length. Decode keeps refusing Version5 with notSupported, so the
	// receiver of a 5.0 client calls this instead (PacketReceiver with acceptVersion5).
	static Result<FixedHeader> DecodeVersion5(uint8 firstByte, uint32 remainingLength) {
		if (remainingLength > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		uint8 typeValue = static_cast<uint8>(firstByte >> 4U);
		uint8 flags = static_cast<uint8>(firstByte & 0x0FU);
		if (typeValue == 0U) {
			return ResultStatus::invalidData;
		}

		PacketType type = static_cast<PacketType>(typeValue);
		if (!IsValidFlags(type, flags)) {
			return ResultStatus::invalidData;
		}

		return FixedHeader{ type, flags, remainingLength };
	}


	// Writes the first byte and the Remaining Length. The type must not be 0, the flags must fit in four bits and match the flags table,
	// and the Remaining Length must not be above MaxVariableByteInteger: otherwise the call returns invalidData or outOfRange and
	// writes nothing. When the whole header does not fit in the writer, it returns bufferOverflow and writes nothing.
	ResultStatus Encode(Writer& writer) const {
		uint8 typeValue = static_cast<uint8>(type);
		if (typeValue == 0U || typeValue > 15U) {
			return ResultStatus::invalidData;
		}

		if (flags > 0x0FU) {
			return ResultStatus::outOfRange;
		}

		if (!IsValidFlags(type, flags)) {
			return ResultStatus::invalidData;
		}

		if (remainingLength > MaxVariableByteInteger) {
			return ResultStatus::outOfRange;
		}

		if (writer.GetFreeSize() < GetEncodedSize(remainingLength)) {
			return ResultStatus::bufferOverflow;
		}

		ResultStatus status = writer.WriteByte(static_cast<uint8>((typeValue << 4U) | flags));
		if (status != ResultStatus::ok) {
			return status;
		}

		return writer.WriteVariableByteInteger(remainingLength);
	}


	// The number of bytes the fixed header takes for a given Remaining Length: one byte of type and flags, then the Variable Byte Integer.
	static std::size_t GetEncodedSize(uint32 remainingLength) {
		return 1U + Writer::GetVariableByteSize(remainingLength);
	}


private:
	// The flags that a type takes. PUBLISH takes any flags, because its DUP, QoS and RETAIN bits are its own. PUBREL, SUBSCRIBE and
	// UNSUBSCRIBE take 0010 (MQTT 3.1.1 section 2.2.2, Table 2.2). Every other type takes 0000.
	static bool IsValidFlags(PacketType type, uint8 flags) {
		if (type == PacketType::Publish) {
			return true;
		}

		uint8 requiredFlags = 0U;
		if (type == PacketType::PublishRelease || type == PacketType::Subscribe || type == PacketType::Unsubscribe) {
			requiredFlags = 0x02U;
		}

		return flags == requiredFlags;
	}
};


}
