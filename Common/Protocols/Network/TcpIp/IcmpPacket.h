#pragma once
// The ICMP message of RFC 792: a type, a code, a checksum, then a type-specific part. Echo Request (type 8) and Echo Reply (type 0)
// carry an identifier and a sequence number, then the data they echo. Destination Unreachable (type 3) carries four unused bytes, then
// the Internet header of the datagram that could not be delivered and the first 64 bits of its data. The codes of Destination
// Unreachable are those of RFC 792, codes 0 to 5, and those that RFC 1122 section 3.2.2.1 adds, codes 6 to 12. Any other type decodes
// to its type and code, with the bytes after the first four as the data view. It is not refused.
//
// The checksum covers the whole ICMP message, from the type to the end of the data (RFC 792, Checksum). Decode refuses a message whose
// checksum does not verify, with checksumMismatch, for every type. Encode computes it.
//
// The data of a decoded message is a view into the message, which must outlive the struct. Encode writes the identifier and the
// sequence number of an echo, and zeros in the unused four bytes of a Destination Unreachable, whatever the fields hold for that type.
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace TcpIp {


struct IcmpPacket {
	static constexpr std::size_t headerSize = 4;
	static constexpr std::size_t echoHeaderSize = 8;
	static constexpr uint8 typeEchoReply = 0;
	static constexpr uint8 typeDestinationUnreachable = 3;
	static constexpr uint8 typeEchoRequest = 8;
	static constexpr uint8 codeNetworkUnreachable = 0;
	static constexpr uint8 codeHostUnreachable = 1;
	static constexpr uint8 codeProtocolUnreachable = 2;
	static constexpr uint8 codePortUnreachable = 3;
	static constexpr uint8 codeFragmentationNeeded = 4;
	static constexpr uint8 codeSourceRouteFailed = 5;
	static constexpr uint8 codeDestinationNetworkUnknown = 6;
	static constexpr uint8 codeDestinationHostUnknown = 7;
	static constexpr uint8 codeSourceHostIsolated = 8;
	static constexpr uint8 codeNetworkAdministrativelyProhibited = 9;
	static constexpr uint8 codeHostAdministrativelyProhibited = 10;
	static constexpr uint8 codeNetworkUnreachableForTypeOfService = 11;
	static constexpr uint8 codeHostUnreachableForTypeOfService = 12;

	uint8 type = 0U;
	uint8 code = 0U;
	uint16 identifier = 0U;
	uint16 sequenceNumber = 0U;
	std::span<const uint8> data;


	// True for the two types whose data starts after an identifier and a sequence number.
	static bool HasEchoFields(uint8 messageType) {
		return messageType == typeEchoRequest || messageType == typeEchoReply;
	}


	// True for the types whose data starts at byte 8: the echoes, and Destination Unreachable with its four unused bytes.
	static bool HasEightByteHeader(uint8 messageType) {
		return HasEchoFields(messageType) || messageType == typeDestinationUnreachable;
	}


	static Result<IcmpPacket> Decode(std::span<const uint8> message) {
		if (message.size() < headerSize) {
			return ResultStatus::invalidData;
		}

		uint8 messageType = message[0];
		if (HasEightByteHeader(messageType) && message.size() < echoHeaderSize) {
			return ResultStatus::invalidData;
		}

		InternetChecksum checksum;
		checksum.Add(message);
		if (checksum.Finish() != 0) {
			return ResultStatus::checksumMismatch;
		}

		IcmpPacket result;
		result.type = messageType;
		result.code = message[1];
		if (HasEchoFields(messageType)) {
			result.identifier = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 4);
			result.sequenceNumber = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 6);
		}

		if (HasEightByteHeader(messageType)) {
			result.data = message.subspan(echoHeaderSize);
		} else {
			result.data = message.subspan(headerSize);
		}

		return result;
	}


	// The next-hop MTU of a Destination Unreachable of code 4 (RFC 1191 section 4): the two bytes after the unused two bytes of the word. Zero when
	// the message is shorter than the eight bytes of the header, or when the router gives none (RFC 1191 section 5). Decode does not read it.
	static uint16 NextHopMtuOf(std::span<const uint8> message) {
		if (message.size() < echoHeaderSize) {
			return 0U;
		}

		return ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 6);
	}


	// The offset of the data in the message: 8 for the echoes and Destination Unreachable, 4 for the other types.
	std::size_t DataOffset() const {
		return HasEightByteHeader(type) ? echoHeaderSize : headerSize;
	}


	// Writes the header of the message at the start of buffer, for dataLength bytes of data that are already in place at DataOffset(), and
	// computes the checksum over the whole message. The data is not touched. Returns the message's length. A buffer too short for the message
	// returns bufferOverflow and writes nothing.
	Result<std::size_t> EncodeHeader(std::span<uint8> buffer, std::size_t dataLength) const {
		std::size_t dataOffset = DataOffset();
		std::size_t messageSize = dataOffset + dataLength;
		if (buffer.size() < messageSize) {
			return ResultStatus::bufferOverflow;
		}

		buffer[0] = type;
		buffer[1] = code;
		buffer[2] = 0U;
		buffer[3] = 0U;
		if (HasEchoFields(type)) {
			ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 4, identifier);
			ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 6, sequenceNumber);
		} else if (dataOffset == echoHeaderSize) {
			buffer[4] = 0U;
			buffer[5] = 0U;
			buffer[6] = 0U;
			buffer[7] = 0U;
		}

		InternetChecksum checksum;
		checksum.Add(buffer.first(messageSize));
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 2, checksum.Finish());
		return messageSize;
	}


	// Writes the message and computes its checksum. Returns the number of bytes written. A buffer too short for the message returns
	// bufferOverflow and writes nothing.
	Result<std::size_t> Encode(std::span<uint8> buffer) const {
		std::size_t dataOffset = DataOffset();
		std::size_t messageSize = dataOffset + data.size();
		if (buffer.size() < messageSize) {
			return ResultStatus::bufferOverflow;
		}

		CopyBytes(buffer.data() + dataOffset, data.data(), data.size());
		return EncodeHeader(buffer, data.size());
	}
};


}
