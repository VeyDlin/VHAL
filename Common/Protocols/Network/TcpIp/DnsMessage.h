#pragma once
// The DNS messages of RFC 1035 that the DNS client (DnsClient.h) uses: the header of section 4.1.1, the question of section 4.1.2, the resource
// record of section 4.1.3 as a view, the names of section 3.1 with the compression of section 4.1.4, and the query that the client sends. The
// codec keeps no state and allocates nothing. Every length is checked against the message, and a failed check returns invalidData; a name that the
// caller gives and that cannot be a name returns invalidParameter.
//
// Names. A name is kept on the wire as labels: each one a length byte and the label, and the name ends with the length 0 of the root (RFC 1035
// 3.1). Encode takes a text name with an optional trailing dot, and the root as ".". It refuses a label over 63 bytes and a name over 255 bytes on
// the wire (RFC 1035 2.3.4), an empty label, and a character that is not a letter, a digit or a hyphen (the name syntax of RFC 1035 2.3.1).
//
// Compression (RFC 1035 4.1.4). A label length with its top two bits set is a pointer to an earlier position of the message. Decode defends
// against a message built to loop or to grow. A pointer must point before its own position, so a name is read forward and a pointer can never
// be its own target. The pointers of one name are limited to 16. The expanded name is limited to 255 bytes on the wire. A pointer outside the
// message, a label that runs past the message, and the reserved label types 0x40 and 0x80 are refused.
//
// Comparison. Names are compared case-insensitively (RFC 1035 2.3.3): only the ASCII letters are folded, and a label length is never a letter.
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>
#include <string_view>


namespace TcpIp {


// The record types and the class that the client reads (RFC 1035 3.2.2 and 3.2.4).
struct DnsCode {
	static constexpr uint16 typeA = 1U;
	static constexpr uint16 typeCname = 5U;
	static constexpr uint16 classInternet = 1U;
};


// The header of RFC 1035 section 4.1.1. The flags are kept as their fields. The Z bits are neither kept nor checked.
struct DnsHeader {
	static constexpr std::size_t size = 12U;
	static constexpr uint8 opcodeQuery = 0U;
	static constexpr uint8 responseCodeNoError = 0U;
	static constexpr uint8 responseCodeServerFailure = 2U;
	static constexpr uint8 responseCodeNameError = 3U;

	uint16 id = 0U;
	bool isResponse = false;
	uint8 opcode = 0U;
	bool authoritative = false;
	bool truncated = false;
	bool recursionDesired = false;
	bool recursionAvailable = false;
	uint8 responseCode = 0U;
	uint16 questionCount = 0U;
	uint16 answerCount = 0U;
	uint16 authorityCount = 0U;
	uint16 additionalCount = 0U;


	// Reads the header at the start of the message. A message shorter than the 12 bytes of the header returns invalidData.
	static Result<DnsHeader> Decode(std::span<const uint8> message) {
		if (message.size() < size) {
			return ResultStatus::invalidData;
		}

		DnsHeader result;
		result.id = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 0);
		uint16 flags = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 2);
		result.isResponse = (flags & 0x8000U) != 0U;
		result.opcode = static_cast<uint8>((flags >> 11U) & 0x0FU);
		result.authoritative = (flags & 0x0400U) != 0U;
		result.truncated = (flags & 0x0200U) != 0U;
		result.recursionDesired = (flags & 0x0100U) != 0U;
		result.recursionAvailable = (flags & 0x0080U) != 0U;
		result.responseCode = static_cast<uint8>(flags & 0x000FU);
		result.questionCount = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 4);
		result.answerCount = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 6);
		result.authorityCount = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 8);
		result.additionalCount = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, 10);
		return result;
	}


	// Writes the header at the start of buffer and returns its size. A buffer shorter than 12 bytes returns bufferOverflow and writes nothing.
	Result<std::size_t> Encode(std::span<uint8> buffer) const {
		if (buffer.size() < size) {
			return ResultStatus::bufferOverflow;
		}

		uint16 flags = static_cast<uint16>(static_cast<uint16>(opcode & 0x0FU) << 11U);
		if (isResponse) {
			flags = static_cast<uint16>(flags | 0x8000U);
		}

		if (authoritative) {
			flags = static_cast<uint16>(flags | 0x0400U);
		}

		if (truncated) {
			flags = static_cast<uint16>(flags | 0x0200U);
		}

		if (recursionDesired) {
			flags = static_cast<uint16>(flags | 0x0100U);
		}

		if (recursionAvailable) {
			flags = static_cast<uint16>(flags | 0x0080U);
		}

		flags = static_cast<uint16>(flags | static_cast<uint16>(responseCode & 0x0FU));
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 0, id);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 2, flags);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 4, questionCount);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 6, answerCount);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 8, authorityCount);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 10, additionalCount);
		return size;
	}
};


// The result of reading a name. wireLength is the name's length on the wire, root byte included. nextOffset is the offset after the name in the
// message: for a name that ends in a pointer, the offset after that pointer, not after the name that the pointer leads to.
struct DnsDecodedName {
	std::size_t wireLength = 0U;
	std::size_t nextOffset = 0U;
};


// Names of RFC 1035 section 3.1, as labels on the wire, with the compression of section 4.1.4 when they are read.
struct DnsName {
	static constexpr std::size_t maximumLabelLength = 63U;
	static constexpr std::size_t maximumWireLength = 255U;
	static constexpr std::size_t maximumPointerJumps = 16U;
	static constexpr uint8 pointerFlags = 0xC0U;


	// Encodes hostname into wire, from the start, and returns the name's length on the wire. A name that is refused writes nothing that the caller
	// may use, and returns invalidParameter; a wire buffer that is too short returns bufferOverflow.
	static Result<std::size_t> Encode(std::string_view hostname, std::span<uint8> wire) {
		if (hostname.empty()) {
			return ResultStatus::invalidParameter;
		}

		if (hostname == ".") {
			if (wire.empty()) {
				return ResultStatus::bufferOverflow;
			}

			wire[0] = 0U;
			std::size_t rootLength = 1U;
			return rootLength;
		}

		std::string_view body = hostname;
		if (body.back() == '.') {
			body.remove_suffix(1U);
		}

		std::size_t written = 0U;
		std::size_t labelStart = 0U;
		for (std::size_t index = 0U; index <= body.size(); index++) {
			if (index < body.size() && body[index] != '.') {
				continue;
			}

			std::size_t labelLength = index - labelStart;
			if (labelLength == 0U || labelLength > maximumLabelLength) {
				return ResultStatus::invalidParameter;
			}

			// The length byte, the label and the root byte that ends the name must all fit in 255 bytes.
			if (written + 1U + labelLength + 1U > maximumWireLength) {
				return ResultStatus::invalidParameter;
			}

			if (written + 1U + labelLength > wire.size()) {
				return ResultStatus::bufferOverflow;
			}

			wire[written] = static_cast<uint8>(labelLength);
			written++;
			for (std::size_t position = labelStart; position < index; position++) {
				if (!IsLabelCharacter(body[position])) {
					return ResultStatus::invalidParameter;
				}

				wire[written] = static_cast<uint8>(body[position]);
				written++;
			}

			labelStart = index + 1U;
		}

		if (written + 1U > wire.size()) {
			return ResultStatus::bufferOverflow;
		}

		wire[written] = 0U;
		written++;
		return written;
	}


	// Reads the name at offset of message into wire, with the pointers followed, and returns its length and the offset after it. A pointer must
	// point before its own position, there are at most maximumPointerJumps of them, and the expanded name is at most 255 bytes. Anything else
	// that is wrong returns invalidData.
	static Result<DnsDecodedName> Decode(std::span<const uint8> message, std::size_t offset, std::span<uint8> wire) {
		std::size_t position = offset;
		std::size_t written = 0U;
		std::size_t jumps = 0U;
		std::size_t nextOffset = 0U;
		bool jumped = false;
		for (;;) {
			if (position >= message.size()) {
				return ResultStatus::invalidData;
			}

			uint8 lengthByte = message[position];
			if ((lengthByte & pointerFlags) == pointerFlags) {
				if (position + 1U >= message.size()) {
					return ResultStatus::invalidData;
				}

				std::size_t target = (static_cast<std::size_t>(lengthByte & 0x3FU) << 8U) | static_cast<std::size_t>(message[position + 1U]);
				if (target >= position || target >= message.size()) {
					return ResultStatus::invalidData;
				}

				jumps++;
				if (jumps > maximumPointerJumps) {
					return ResultStatus::invalidData;
				}

				if (!jumped) {
					nextOffset = position + 2U;
				}

				jumped = true;
				position = target;
				continue;
			}

			if ((lengthByte & pointerFlags) != 0) {
				return ResultStatus::invalidData;
			}

			if (lengthByte == 0U) {
				if (written + 1U > maximumWireLength || written + 1U > wire.size()) {
					return ResultStatus::invalidData;
				}

				wire[written] = 0U;
				written++;
				if (!jumped) {
					nextOffset = position + 1U;
				}

				DnsDecodedName result;
				result.wireLength = written;
				result.nextOffset = nextOffset;
				return result;
			}

			std::size_t labelLength = lengthByte;
			if (position + 1U + labelLength > message.size()) {
				return ResultStatus::invalidData;
			}

			if (written + 1U + labelLength + 1U > maximumWireLength || written + 1U + labelLength + 1U > wire.size()) {
				return ResultStatus::invalidData;
			}

			wire[written] = lengthByte;
			CopyBytes(wire.data() + written + 1U, message.data() + position + 1U, labelLength);
			written += 1U + labelLength;
			position += 1U + labelLength;
		}
	}


	// True when the two names are the same, with the ASCII letters compared without their case (RFC 1035 2.3.3). Both are names on the wire.
	static bool Same(std::span<const uint8> first, std::span<const uint8> second) {
		if (first.size() != second.size()) {
			return false;
		}

		for (std::size_t index = 0U; index < first.size(); index++) {
			if (FoldCase(first[index]) != FoldCase(second[index])) {
				return false;
			}
		}

		return true;
	}


private:
	static bool IsLabelCharacter(char character) {
		return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') ||
			character == '-';
	}


	static uint8 FoldCase(uint8 value) {
		if (value >= 0x41U && value <= 0x5AU) {
			return static_cast<uint8>(value + 0x20U);
		}

		return value;
	}
};


// A question of RFC 1035 section 4.1.2. Its name is written into the wire buffer that the caller gives to Decode, and nameLength is its length.
struct DnsQuestion {
	std::size_t nameLength = 0U;
	uint16 type = 0U;
	uint16 recordClass = 0U;
	std::size_t nextOffset = 0U;


	// Reads the question at offset: its name, then QTYPE and QCLASS.
	static Result<DnsQuestion> Decode(std::span<const uint8> message, std::size_t offset, std::span<uint8> wire) {
		Result<DnsDecodedName> name = DnsName::Decode(message, offset, wire);
		if (name.IsErr()) {
			return name.Error();
		}

		std::size_t fields = name.Value().nextOffset;
		if (fields + 4U > message.size()) {
			return ResultStatus::invalidData;
		}

		DnsQuestion result;
		result.nameLength = name.Value().wireLength;
		result.type = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, fields);
		result.recordClass = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, fields + 2U);
		result.nextOffset = fields + 4U;
		return result;
	}
};


// A resource record of RFC 1035 section 4.1.3, as a view. Its owner name is written into the wire buffer that the caller gives to Decode. Its data
// is not copied: dataOffset and dataLength give its place in the message, and Data() returns it as a span.
struct DnsResourceRecord {
	static constexpr std::size_t fixedSize = 10U;

	std::size_t ownerLength = 0U;
	uint16 type = 0U;
	uint16 recordClass = 0U;
	uint32 timeToLive = 0U;
	std::size_t dataOffset = 0U;
	std::size_t dataLength = 0U;
	std::size_t nextOffset = 0U;


	// Reads the record at offset. A record whose fixed fields or data run past the message returns invalidData.
	static Result<DnsResourceRecord> Decode(std::span<const uint8> message, std::size_t offset, std::span<uint8> ownerWire) {
		Result<DnsDecodedName> owner = DnsName::Decode(message, offset, ownerWire);
		if (owner.IsErr()) {
			return owner.Error();
		}

		std::size_t fields = owner.Value().nextOffset;
		if (fields + fixedSize > message.size()) {
			return ResultStatus::invalidData;
		}

		DnsResourceRecord result;
		result.ownerLength = owner.Value().wireLength;
		result.type = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, fields);
		result.recordClass = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, fields + 2U);
		result.timeToLive = ByteOrderCodec::Get<uint32, ByteOrder::big>(message, fields + 4U);
		result.dataLength = ByteOrderCodec::Get<uint16, ByteOrder::big>(message, fields + 8U);
		result.dataOffset = fields + fixedSize;
		if (result.dataOffset + result.dataLength > message.size()) {
			return ResultStatus::invalidData;
		}

		result.nextOffset = result.dataOffset + result.dataLength;
		return result;
	}


	// The data of the record, as a view of the message it was read from.
	std::span<const uint8> Data(std::span<const uint8> message) const {
		return message.subspan(dataOffset, dataLength);
	}
};


// The query that the client sends: a header with RD set and one question, of type A in class IN (RFC 1035 4.1.1 and 4.1.2).
struct DnsQuery {
	// Writes the query into buffer and returns its length. wireName is the question name, already encoded by DnsName::Encode. A buffer too short
	// for the query returns bufferOverflow and writes nothing.
	static Result<std::size_t> Encode(uint16 id, std::span<const uint8> wireName, std::span<uint8> buffer) {
		std::size_t length = DnsHeader::size + wireName.size() + 4U;
		if (buffer.size() < length) {
			return ResultStatus::bufferOverflow;
		}

		DnsHeader header;
		header.id = id;
		header.recursionDesired = true;
		header.questionCount = 1U;
		Result<std::size_t> headerLength = header.Encode(buffer);
		if (headerLength.IsErr()) {
			return headerLength.Error();
		}

		CopyBytes(buffer.data() + DnsHeader::size, wireName.data(), wireName.size());
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, DnsHeader::size + wireName.size(), DnsCode::typeA);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, DnsHeader::size + wireName.size() + 2U, DnsCode::classInternet);
		return length;
	}
};


}
