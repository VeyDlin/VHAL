#pragma once
#include <Protocols/VUB/Bytes.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace VUB {


// The wire values of the requests layer. Kinds are byte 0 of a packet; codes are the FINAL code byte. The layer's packets are the payloads
// of the layer below: a request is 01 id number(2) tag(1) body, an interim is 02 number(2) tag(1) index(1) status(1), and a final is
// 03 number(2) tag(1) code(1), with status(1) and body after code 0.
namespace RequestWire {
	inline constexpr uint8 KindRequest = 0x01;
	inline constexpr uint8 KindInterim = 0x02;
	inline constexpr uint8 KindFinal = 0x03;
	inline constexpr uint8 KindEvent = 0x04;
	inline constexpr uint8 KindCancel = 0x05;
	// The transfer kinds: START opens a transfer, ASK is the receiver's request for ranges of parts, PART carries one part of the data, and
	// END is the upload's answer with the CRC-32. Each one is a packet of the requests layer, numbered and tagged like the others.
	inline constexpr uint8 KindStart = 0x06;
	inline constexpr uint8 KindAsk = 0x07;
	inline constexpr uint8 KindPart = 0x08;
	inline constexpr uint8 KindEnd = 0x09;
	// The upload kinds: UPLOAD ASK is the receiver's ask on an upload, with the layout of ASK, and UPLOAD PART is the sender's part on an upload,
	// with the layout of PART. Each kind has one direction, so a layer that runs downloads and uploads cannot mix their packets.
	inline constexpr uint8 KindUploadAsk = 0x0A;
	inline constexpr uint8 KindUploadPart = 0x0B;
	inline constexpr std::size_t RequestHeader = 5;
	inline constexpr std::size_t InterimSize = 6;
	inline constexpr std::size_t FinalHeader = 6;
	inline constexpr std::size_t FinalErrorSize = 5;
	inline constexpr std::size_t EventHeader = 2;
	inline constexpr std::size_t CancelSize = 4;
	inline constexpr std::size_t StartSize = 15;
	inline constexpr std::size_t StartCrcSize = 19;
	inline constexpr std::size_t AskHeader = 10;
	inline constexpr std::size_t PartHeader = 4;
	inline constexpr std::size_t EndSize = 5;
	inline constexpr std::size_t EndCrcSize = 9;
	// The START tail of an upload request: it follows the user body, and carries size, partBytes, width and dataTag, and the CRC-32 after
	// them when the source knows it.
	inline constexpr std::size_t UploadTailSize = 11;
	inline constexpr std::size_t UploadTailCrcSize = 15;
	// The CRC-32 of a transfer is four bytes. A download's FINAL carries it after its status when the layer has TransferCrc, so the FINAL is ten.
	inline constexpr std::size_t CrcBytes = 4;
	inline constexpr std::size_t FinalCrcSize = FinalHeader + CrcBytes;
	inline constexpr uint8 CodeOk = 0;
	inline constexpr uint8 CodeCancelled = 1;
	inline constexpr uint8 CodeNotSupported = 2;
	inline constexpr uint8 CodeInvalidData = 3;
	inline constexpr uint8 CodeBusy = 4;
	inline constexpr uint8 CodeTimeout = 5;
	inline constexpr uint8 CodeInvalidParameter = 6;
	// The error code of a transfer whose data changed under it: the source's tag, or the data tag of a resumed START, does not match. Version 1
	// reads it as invalidData, as ResultOfCode does for every code it does not name.
	inline constexpr uint8 CodeDataChanged = 7;
	inline constexpr uint8 StatusCancelRefused = 0xF8;
	inline constexpr uint8 StatusReservedFrom = 0xF0;
	// The index of an interim is one byte: 255 is the last index, and no interim takes an index after it.
	inline constexpr uint8 LastInterimIndex = 255;
	// The part number is 1 to 4 bytes wide on the wire, and an ASK holds one flags byte with these bits.
	inline constexpr uint8 MaxPartWidth = 4;
	inline constexpr uint8 AskDoneFlag = 0x01;
	inline constexpr uint8 AskResumeFlag = 0x02;


	// The result of a final code. Codes 8 to 255 are not used by version 1, and a requester refuses them as invalidData.
	inline ResultStatus ResultOfCode(uint8 code) {
		if (code == CodeCancelled) {
			return ResultStatus::operationCancelled;
		}

		if (code == CodeNotSupported) {
			return ResultStatus::notSupported;
		}

		if (code == CodeBusy) {
			return ResultStatus::busy;
		}

		if (code == CodeTimeout) {
			return ResultStatus::timeout;
		}

		if (code == CodeInvalidParameter) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::invalidData;
	}


	// A range of parts that a receiver asks for: the first part, and the count of parts after it.
	struct PartRange {
		uint32 first = 0;
		uint16 length = 0;
	};


	// The fields of a START. hasCrc selects the longer form, which carries the CRC-32 of the whole data after the data tag.
	struct StartFields {
		uint16 number = 0;
		uint8 tag = 0;
		uint32 size = 0;
		uint16 partBytes = 0;
		uint8 width = 0;
		uint32 dataTag = 0;
		bool hasCrc = false;
		uint32 crc = 0;
	};


	// The fields of an ASK. count is set by DecodeAsk; EncodeAsk writes the size of the span of ranges it is given.
	struct AskFields {
		uint16 number = 0;
		uint8 tag = 0;
		uint8 flags = 0;
		uint32 dataTag = 0;
		uint8 count = 0;
	};


	// The fields of a PART. The bytes of the part follow the header, and are not a field.
	struct PartFields {
		uint16 number = 0;
		uint8 tag = 0;
		uint32 index = 0;
	};


	// The fields of an END. hasCrc selects the longer form, which carries the CRC-32 that the receiver computed.
	struct EndFields {
		uint16 number = 0;
		uint8 tag = 0;
		uint8 code = 0;
		bool hasCrc = false;
		uint32 crc = 0;
	};


	// True when a part number of width bytes is valid: 1 to 4 bytes.
	inline bool ValidPartWidth(uint8 width) {
		return width >= 1 && width <= MaxPartWidth;
	}


	// The largest part index a part number of width bytes holds.
	inline uint32 MaxPartIndex(uint8 width) {
		if (width >= MaxPartWidth) {
			return 0xFFFFFFFFu;
		}

		return (1u << (8u * width)) - 1u;
	}


	// The smallest width, from 1 to 4 bytes, whose part numbers hold maxIndex. Every 32-bit index fits in 4 bytes.
	inline uint8 PartWidthFor(uint32 maxIndex) {
		uint8 width = 1;
		while (width < MaxPartWidth && maxIndex > MaxPartIndex(width)) {
			width++;
		}

		return width;
	}


	// Writes a START into out: kind, number, tag, size, partBytes, width, dataTag, and the CRC-32 when hasCrc. Returns its length, or 0 when
	// out is too small, the width is not 1 to 4 bytes, or the part size is 0.
	inline std::size_t EncodeStart(const StartFields& start, std::span<uint8> out) {
		const std::size_t length = start.hasCrc ? StartCrcSize : StartSize;
		if (out.size() < length || !ValidPartWidth(start.width) || start.partBytes == 0) {
			return 0;
		}

		out[0] = KindStart;
		PutLe16(out.data() + 1, start.number);
		out[3] = start.tag;
		PutLe32(out.data() + 4, start.size);
		PutLe16(out.data() + 8, start.partBytes);
		out[10] = start.width;
		PutLe32(out.data() + 11, start.dataTag);
		if (start.hasCrc) {
			PutLe32(out.data() + 15, start.crc);
		}

		return length;
	}


	// Reads a START. The length of the packet selects the form: 15 bytes without a CRC, 19 with one. Returns false for another kind, another
	// length, a width that is not 1 to 4 bytes, or a part size of 0.
	inline bool DecodeStart(std::span<const uint8> packet, StartFields& start) {
		if (packet.empty() || packet[0] != KindStart) {
			return false;
		}

		if (packet.size() != StartSize && packet.size() != StartCrcSize) {
			return false;
		}

		start.number = GetLe16(packet.data() + 1);
		start.tag = packet[3];
		start.size = GetLe32(packet.data() + 4);
		start.partBytes = GetLe16(packet.data() + 8);
		start.width = packet[10];
		start.dataTag = GetLe32(packet.data() + 11);
		start.hasCrc = packet.size() == StartCrcSize;
		start.crc = start.hasCrc ? GetLe32(packet.data() + 15) : 0;
		return ValidPartWidth(start.width) && start.partBytes != 0;
	}


	// Writes an ASK into out: kind, number, tag, flags, dataTag, the count of ranges, then each range as first (width bytes) and length (2
	// bytes). The count is the size of ranges, which holds 255 at most, and every range has a length of at least 1 and a first part that the
	// width holds. Returns the length, or 0 when a value does not fit or out is too small.
	inline std::size_t EncodeAskOfKind(uint8 kind, const AskFields& ask, std::span<const PartRange> ranges, uint8 width, std::span<uint8> out) {
		if (!ValidPartWidth(width) || ranges.size() > 255) {
			return 0;
		}

		const std::size_t rangeBytes = static_cast<std::size_t>(width) + 2;
		const std::size_t length = AskHeader + ranges.size() * rangeBytes;
		if (out.size() < length) {
			return 0;
		}

		out[0] = kind;
		PutLe16(out.data() + 1, ask.number);
		out[3] = ask.tag;
		out[4] = ask.flags;
		PutLe32(out.data() + 5, ask.dataTag);
		out[9] = static_cast<uint8>(ranges.size());
		std::size_t at = AskHeader;
		for (const PartRange& range : ranges) {
			if (range.length == 0 || range.first > MaxPartIndex(width)) {
				return 0;
			}

			for (uint8 byte = 0; byte < width; byte++) {
				out[at + byte] = static_cast<uint8>(range.first >> (8u * byte));
			}

			PutLe16(out.data() + at + width, range.length);
			at += rangeBytes;
		}

		return length;
	}


	// Writes an ASK of a download into out. See EncodeAskOfKind.
	inline std::size_t EncodeAsk(const AskFields& ask, std::span<const PartRange> ranges, uint8 width, std::span<uint8> out) {
		return EncodeAskOfKind(KindAsk, ask, ranges, width, out);
	}


	// Writes an UPLOAD ASK into out, with the layout of an ASK. See EncodeAskOfKind.
	inline std::size_t EncodeUploadAsk(const AskFields& ask, std::span<const PartRange> ranges, uint8 width, std::span<uint8> out) {
		return EncodeAskOfKind(KindUploadAsk, ask, ranges, width, out);
	}


	// Reads an ASK into ask and ranges. The count byte must match the bytes that follow it, and the ranges must fit the span: a packet with
	// more ranges than the span holds returns false, and so does a range of length 0. Returns false for another kind or a bad length.
	inline bool DecodeAskOfKind(uint8 kind, std::span<const uint8> packet, uint8 width, AskFields& ask, std::span<PartRange> ranges) {
		if (!ValidPartWidth(width) || packet.size() < AskHeader || packet[0] != kind) {
			return false;
		}

		const std::size_t rangeBytes = static_cast<std::size_t>(width) + 2;
		const std::size_t count = (packet.size() - AskHeader) / rangeBytes;
		if ((packet.size() - AskHeader) % rangeBytes != 0 || count != packet[9] || count > ranges.size()) {
			return false;
		}

		ask.number = GetLe16(packet.data() + 1);
		ask.tag = packet[3];
		ask.flags = packet[4];
		ask.dataTag = GetLe32(packet.data() + 5);
		ask.count = static_cast<uint8>(count);
		std::size_t at = AskHeader;
		for (std::size_t index = 0; index < count; index++) {
			uint32 first = 0;
			for (uint8 byte = 0; byte < width; byte++) {
				first |= static_cast<uint32>(packet[at + byte]) << (8u * byte);
			}

			PartRange& range = ranges[index];
			range.first = first;
			range.length = GetLe16(packet.data() + at + width);
			if (range.length == 0) {
				return false;
			}

			at += rangeBytes;
		}

		return true;
	}


	// Reads an ASK of a download. See DecodeAskOfKind.
	inline bool DecodeAsk(std::span<const uint8> packet, uint8 width, AskFields& ask, std::span<PartRange> ranges) {
		return DecodeAskOfKind(KindAsk, packet, width, ask, ranges);
	}


	// Reads an UPLOAD ASK. See DecodeAskOfKind.
	inline bool DecodeUploadAsk(std::span<const uint8> packet, uint8 width, AskFields& ask, std::span<PartRange> ranges) {
		return DecodeAskOfKind(KindUploadAsk, packet, width, ask, ranges);
	}


	// Writes a PART of a download, or an UPLOAD PART with kind, into out: kind, number, tag, the index (width bytes), and the bytes of the part.
	// Returns the length, or 0 when the index does not fit the width, the part is empty, or out is too small.
	inline std::size_t EncodePartOfKind(uint8 kind, const PartFields& part, std::span<const uint8> bytes, uint8 width, std::span<uint8> out) {
		if (!ValidPartWidth(width) || part.index > MaxPartIndex(width) || bytes.empty()) {
			return 0;
		}

		const std::size_t headerBytes = PartHeader + static_cast<std::size_t>(width);
		const std::size_t length = headerBytes + bytes.size();
		if (out.size() < length) {
			return 0;
		}

		out[0] = kind;
		PutLe16(out.data() + 1, part.number);
		out[3] = part.tag;
		for (uint8 byte = 0; byte < width; byte++) {
			out[PartHeader + byte] = static_cast<uint8>(part.index >> (8u * byte));
		}

		// The sender reads the part into out at the place the part takes, so the bytes are already there and need no copy. CopyBytes needs
		// two distinct ranges, so the copy runs only when the bytes come from elsewhere.
		if (bytes.data() != out.data() + headerBytes) {
			CopyBytes(out.data() + headerBytes, bytes.data(), bytes.size());
		}

		return length;
	}


	// Writes a PART of a download into out. See EncodePartOfKind.
	inline std::size_t EncodePart(const PartFields& part, std::span<const uint8> bytes, uint8 width, std::span<uint8> out) {
		return EncodePartOfKind(KindPart, part, bytes, width, out);
	}


	// Writes an UPLOAD PART into out. See EncodePartOfKind.
	inline std::size_t EncodeUploadPart(const PartFields& part, std::span<const uint8> bytes, uint8 width, std::span<uint8> out) {
		return EncodePartOfKind(KindUploadPart, part, bytes, width, out);
	}


	// Reads a PART, or an UPLOAD PART with kind, into part and bytes: bytes is set to the data after the index. Returns false for another kind,
	// a width that is not 1 to 4 bytes, or a packet with no data after the index.
	inline bool DecodePartOfKind(uint8 kind, std::span<const uint8> packet, uint8 width, PartFields& part, std::span<const uint8>& bytes) {
		if (!ValidPartWidth(width) || packet.empty() || packet[0] != kind) {
			return false;
		}

		const std::size_t headerBytes = PartHeader + static_cast<std::size_t>(width);
		if (packet.size() <= headerBytes) {
			return false;
		}

		part.number = GetLe16(packet.data() + 1);
		part.tag = packet[3];
		part.index = 0;
		for (uint8 byte = 0; byte < width; byte++) {
			part.index |= static_cast<uint32>(packet[PartHeader + byte]) << (8u * byte);
		}

		bytes = packet.subspan(headerBytes);
		return true;
	}


	// Reads a PART of a download. See DecodePartOfKind.
	inline bool DecodePart(std::span<const uint8> packet, uint8 width, PartFields& part, std::span<const uint8>& bytes) {
		return DecodePartOfKind(KindPart, packet, width, part, bytes);
	}


	// Reads an UPLOAD PART. See DecodePartOfKind.
	inline bool DecodeUploadPart(std::span<const uint8> packet, uint8 width, PartFields& part, std::span<const uint8>& bytes) {
		return DecodePartOfKind(KindUploadPart, packet, width, part, bytes);
	}


	// Writes the START tail of an upload request into out: size(4), partBytes(2), width(1) and dataTag(4), then the CRC-32 when hasCrc. The
	// number and tag are the request's own, so the tail has none. Returns the length, or 0 when the width is not 1 to 4 bytes, the part size is
	// 0, or out is too small.
	inline std::size_t EncodeUploadTail(const StartFields& start, std::span<uint8> out) {
		const std::size_t length = start.hasCrc ? UploadTailCrcSize : UploadTailSize;
		if (out.size() < length || !ValidPartWidth(start.width) || start.partBytes == 0) {
			return 0;
		}

		PutLe32(out.data(), start.size);
		PutLe16(out.data() + 4, start.partBytes);
		out[6] = start.width;
		PutLe32(out.data() + 7, start.dataTag);
		if (start.hasCrc) {
			PutLe32(out.data() + 11, start.crc);
		}

		return length;
	}


	// Reads the START tail of an upload request, which the caller cuts from the packet after the user body. The length of the tail selects
	// the form: 11 bytes without a CRC, 15 with one. Returns false for another length, a width that is not 1 to 4 bytes, or a part size of 0.
	inline bool DecodeUploadTail(std::span<const uint8> tail, StartFields& start) {
		if (tail.size() != UploadTailSize && tail.size() != UploadTailCrcSize) {
			return false;
		}

		start.size = GetLe32(tail.data());
		start.partBytes = GetLe16(tail.data() + 4);
		start.width = tail[6];
		start.dataTag = GetLe32(tail.data() + 7);
		start.hasCrc = tail.size() == UploadTailCrcSize;
		start.crc = start.hasCrc ? GetLe32(tail.data() + 11) : 0;
		return ValidPartWidth(start.width) && start.partBytes != 0;
	}


	// Writes an END into out: kind, number, tag, code, and the CRC-32 when hasCrc. Returns its length, or 0 when out is too small.
	inline std::size_t EncodeEnd(const EndFields& end, std::span<uint8> out) {
		const std::size_t length = end.hasCrc ? EndCrcSize : EndSize;
		if (out.size() < length) {
			return 0;
		}

		out[0] = KindEnd;
		PutLe16(out.data() + 1, end.number);
		out[3] = end.tag;
		out[4] = end.code;
		if (end.hasCrc) {
			PutLe32(out.data() + 5, end.crc);
		}

		return length;
	}


	// Reads an END. The length selects the form: 5 bytes without a CRC, 9 with one. Returns false for another kind or length.
	inline bool DecodeEnd(std::span<const uint8> packet, EndFields& end) {
		if (packet.empty() || packet[0] != KindEnd) {
			return false;
		}

		if (packet.size() != EndSize && packet.size() != EndCrcSize) {
			return false;
		}

		end.number = GetLe16(packet.data() + 1);
		end.tag = packet[3];
		end.code = packet[4];
		end.hasCrc = packet.size() == EndCrcSize;
		end.crc = end.hasCrc ? GetLe32(packet.data() + 5) : 0;
		return true;
	}


}

}
