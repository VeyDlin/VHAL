#pragma once
// The TCP segment of RFC 9293 section 3.1: the ports, the sequence and acknowledgment numbers, the flags, the window, the options and the
// data. The header is 20 bytes, and the data offset gives its length in 32-bit words. The only option this codec reads is the maximum segment
// size of RFC 9293 section 3.7.1, and the codec writes it when it is set. Other options are skipped by their length.
//
// Decode checks, in this order: the size and the data offset, the checksum over the pseudo-header of RFC 9293 section 3.1, and the options.
// A checksum of zero is not an exception for TCP, unlike UDP: the segment is refused when its checksum does not verify. The urgent pointer
// is read past and not used. The data of a decoded segment is a view into the segment, which must outlive the struct.
//
// Encode writes the header with the checksum over the pseudo-header and the segment. It writes the MSS option when maximumSegmentSize is not
// zero, and it leaves the urgent pointer at zero. RFC 9293 section 3.7.1 (MUST-65) allows the MSS option only in a SYN segment, so the caller
// sets maximumSegmentSize for a SYN only. The codec does not check this.
//
// ResetFor builds the reset that a closed port sends in answer to a segment (RFC 9293 section 3.10.7.1).
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace TcpIp {


struct TcpSegment {
	static constexpr std::size_t minimumHeaderSize = 20;
	static constexpr std::size_t maximumSegmentLength = 65535;
	static constexpr uint8 flagFin = 0x01;
	static constexpr uint8 flagSyn = 0x02;
	static constexpr uint8 flagReset = 0x04;
	static constexpr uint8 flagPush = 0x08;
	static constexpr uint8 flagAcknowledge = 0x10;
	static constexpr uint8 flagUrgent = 0x20;

	uint16 sourcePort = 0U;
	uint16 destinationPort = 0U;
	uint32 sequence = 0U;
	uint32 acknowledgment = 0U;
	uint8 flags = 0U;
	uint16 window = 0U;
	uint16 maximumSegmentSize = 0U;
	std::span<const uint8> data;


private:
	static constexpr uint8 optionEndOfList = 0U;
	static constexpr uint8 optionNoOperation = 1U;
	static constexpr uint8 optionMaximumSegmentSize = 2U;
	static constexpr std::size_t maximumSegmentSizeOptionLength = 4;


public:
	// Reads the segment. The span is the TCP segment of the IP payload, so it has the length the IPv4 header gave, with no Ethernet padding.
	static Result<TcpSegment> Decode(Ipv4Address sourceAddress, Ipv4Address destinationAddress, std::span<const uint8> segment) {
		if (segment.size() < minimumHeaderSize || segment.size() > maximumSegmentLength) {
			return ResultStatus::invalidData;
		}

		std::size_t headerLength = static_cast<std::size_t>(segment[12] >> 4U) * 4U;
		if (headerLength < minimumHeaderSize || headerLength > segment.size()) {
			return ResultStatus::invalidData;
		}

		InternetChecksum sum;
		Ipv4Packet::AddPseudoHeader(sum, sourceAddress, destinationAddress, Ipv4Packet::protocolTcp, static_cast<uint16>(segment.size()));
		sum.Add(segment);
		if (sum.Finish() != 0) {
			return ResultStatus::checksumMismatch;
		}

		TcpSegment result;
		result.sourcePort = ByteOrderCodec::Get<uint16, ByteOrder::big>(segment, 0);
		result.destinationPort = ByteOrderCodec::Get<uint16, ByteOrder::big>(segment, 2);
		result.sequence = ByteOrderCodec::Get<uint32, ByteOrder::big>(segment, 4);
		result.acknowledgment = ByteOrderCodec::Get<uint32, ByteOrder::big>(segment, 8);
		result.flags = segment[13];
		result.window = ByteOrderCodec::Get<uint16, ByteOrder::big>(segment, 14);

		std::size_t position = minimumHeaderSize;
		while (position < headerLength) {
			uint8 kind = segment[position];
			if (kind == optionEndOfList) {
				break;
			}

			if (kind == optionNoOperation) {
				position++;
				continue;
			}

			if (position + 1 >= headerLength) {
				return ResultStatus::invalidData;
			}

			std::size_t optionLength = segment[position + 1];
			if (optionLength < 2 || position + optionLength > headerLength) {
				return ResultStatus::invalidData;
			}

			if (kind == optionMaximumSegmentSize) {
				if (optionLength != maximumSegmentSizeOptionLength) {
					return ResultStatus::invalidData;
				}

				result.maximumSegmentSize = ByteOrderCodec::Get<uint16, ByteOrder::big>(segment, position + 2);
			}

			position += optionLength;
		}

		result.data = segment.subspan(headerLength);
		return result;
	}


	// The length of the header that Encode writes: 24 bytes with the MSS option, 20 without it.
	std::size_t HeaderSize() const {
		if (maximumSegmentSize != 0U) {
			return minimumHeaderSize + maximumSegmentSizeOptionLength;
		}

		return minimumHeaderSize;
	}


	// The sequence space that the segment occupies: its data, and one number each for SYN and FIN (RFC 9293 section 3.4).
	uint32 SequenceLength() const {
		uint32 length = static_cast<uint32>(data.size());
		if (Has(flagSyn)) {
			length++;
		}

		if (Has(flagFin)) {
			length++;
		}

		return length;
	}


	// True when the flag is set.
	bool Has(uint8 flag) const {
		return (flags & flag) != 0U;
	}


	// Writes the header at the start of buffer, for dataLength bytes of data that are already in place at HeaderSize(), and computes the
	// checksum over the pseudo-header and the whole segment. The data is not touched. Returns the segment's length. A segment longer than
	// 65535 bytes returns outOfRange, and a buffer too short for it returns bufferOverflow; neither writes anything.
	Result<std::size_t> EncodeHeader(Ipv4Address sourceAddress, Ipv4Address destinationAddress, std::span<uint8> buffer, std::size_t dataLength) const {
		std::size_t headerLength = HeaderSize();
		if (dataLength > maximumSegmentLength - headerLength) {
			return ResultStatus::outOfRange;
		}

		std::size_t segmentLength = headerLength + dataLength;
		if (buffer.size() < segmentLength) {
			return ResultStatus::bufferOverflow;
		}

		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 0, sourcePort);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 2, destinationPort);
		ByteOrderCodec::Put<uint32, ByteOrder::big>(buffer, 4, sequence);
		ByteOrderCodec::Put<uint32, ByteOrder::big>(buffer, 8, acknowledgment);
		buffer[12] = static_cast<uint8>((headerLength / 4U) << 4U);
		buffer[13] = flags;
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 14, window);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 16, 0);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 18, 0);
		if (maximumSegmentSize != 0U) {
			buffer[20] = optionMaximumSegmentSize;
			buffer[21] = static_cast<uint8>(maximumSegmentSizeOptionLength);
			ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 22, maximumSegmentSize);
		}

		InternetChecksum sum;
		Ipv4Packet::AddPseudoHeader(sum, sourceAddress, destinationAddress, Ipv4Packet::protocolTcp, static_cast<uint16>(segmentLength));
		sum.Add(buffer.first(segmentLength));
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 16, sum.Finish());
		return segmentLength;
	}


	// Writes the segment with its data copied in and its checksum, and returns the number of bytes written. A segment longer than 65535
	// bytes returns outOfRange, and a buffer too short for it returns bufferOverflow; neither writes anything.
	Result<std::size_t> Encode(Ipv4Address sourceAddress, Ipv4Address destinationAddress, std::span<uint8> buffer) const {
		if (data.size() > maximumSegmentLength - HeaderSize()) {
			return ResultStatus::outOfRange;
		}

		std::size_t segmentLength = HeaderSize() + data.size();
		if (buffer.size() < segmentLength) {
			return ResultStatus::bufferOverflow;
		}

		CopyBytes(buffer.data() + HeaderSize(), data.data(), data.size());
		return EncodeHeader(sourceAddress, destinationAddress, buffer, data.size());
	}


	// The segment that answers the received one when no connection exists (RFC 9293 section 3.10.7.1). A segment with an ACK gets a reset
	// whose sequence is its acknowledgment. Any other one gets sequence 0 and an acknowledgment of its sequence plus SequenceLength(). The
	// ports are swapped. A received reset is not answered, and the function returns false and leaves reset alone.
	static bool ResetFor(const TcpSegment& received, TcpSegment& reset) {
		if (received.Has(flagReset)) {
			return false;
		}

		reset = TcpSegment();
		reset.sourcePort = received.destinationPort;
		reset.destinationPort = received.sourcePort;
		if (received.Has(flagAcknowledge)) {
			reset.sequence = received.acknowledgment;
			reset.flags = flagReset;
		} else {
			reset.sequence = 0U;
			reset.acknowledgment = received.sequence + received.SequenceLength();
			reset.flags = static_cast<uint8>(flagReset | flagAcknowledge);
		}

		return true;
	}
};


}
