#pragma once
// The UDP datagram of RFC 768: a source port, a destination port, a length, a checksum, then the data. The length counts the header
// and the data, and it is at least 8 and at most the IP payload length; anything else returns invalidData. The checksum covers the
// IPv4 pseudo-header of RFC 768 as well as the datagram, so Decode and Encode take the source and destination addresses.
//
// A checksum of zero on receive means that the sender computed none, and the datagram is accepted without a check (RFC 768; RFC 1122
// section 4.1.3.4). A checksum that is present and does not verify returns checksumMismatch. On transmit, a computed checksum of zero
// is sent as 0xFFFF, because zero means no checksum (RFC 768; RFC 1122 section 4.1.3.4).
//
// The data of a decoded datagram is a view into the datagram, which must outlive the struct. The length and the checksum are the
// values that were received. Encode writes its own length and checksum and ignores those two fields.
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


struct UdpPacket {
	static constexpr std::size_t headerSize = 8;
	static constexpr std::size_t maximumDatagramSize = 65535;
	static constexpr uint16 noChecksum = 0;
	static constexpr uint16 transmittedZeroChecksum = 0xFFFF;

	uint16 sourcePort = 0U;
	uint16 destinationPort = 0U;
	uint16 length = 0U;
	uint16 checksum = 0U;
	std::span<const uint8> data;


	// Reads the datagram. The span is the IP payload, so it is the length the IPv4 header gave, with no Ethernet padding.
	static Result<UdpPacket> Decode(Ipv4Address sourceAddress, Ipv4Address destinationAddress, std::span<const uint8> datagram) {
		if (datagram.size() < headerSize) {
			return ResultStatus::invalidData;
		}

		std::size_t datagramLength = ByteOrderCodec::Get<uint16, ByteOrder::big>(datagram, 4);
		if (datagramLength < headerSize || datagramLength > datagram.size()) {
			return ResultStatus::invalidData;
		}

		UdpPacket result;
		result.sourcePort = ByteOrderCodec::Get<uint16, ByteOrder::big>(datagram, 0);
		result.destinationPort = ByteOrderCodec::Get<uint16, ByteOrder::big>(datagram, 2);
		result.length = static_cast<uint16>(datagramLength);
		result.checksum = ByteOrderCodec::Get<uint16, ByteOrder::big>(datagram, 6);
		if (result.checksum != noChecksum) {
			InternetChecksum sum;
			Ipv4Packet::AddPseudoHeader(sum, sourceAddress, destinationAddress, Ipv4Packet::protocolUdp, result.length);
			sum.Add(datagram.first(datagramLength));
			if (sum.Finish() != 0) {
				return ResultStatus::checksumMismatch;
			}
		}

		result.data = datagram.subspan(headerSize, datagramLength - headerSize);
		return result;
	}


	// Writes the header at the start of buffer, for dataLength bytes of data that are already in place at headerSize, and computes the checksum
	// over the pseudo-header and the whole datagram. The data is not touched. Returns the datagram's length. A datagram longer than 65535 bytes
	// returns outOfRange, and a buffer too short for it returns bufferOverflow; neither writes anything.
	Result<std::size_t> EncodeHeader(Ipv4Address sourceAddress, Ipv4Address destinationAddress, std::span<uint8> buffer, std::size_t dataLength) const {
		std::size_t datagramLength = headerSize + dataLength;
		if (datagramLength > maximumDatagramSize) {
			return ResultStatus::outOfRange;
		}

		if (buffer.size() < datagramLength) {
			return ResultStatus::bufferOverflow;
		}

		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 0, sourcePort);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 2, destinationPort);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 4, static_cast<uint16>(datagramLength));
		buffer[6] = 0U;
		buffer[7] = 0U;

		InternetChecksum sum;
		Ipv4Packet::AddPseudoHeader(sum, sourceAddress, destinationAddress, Ipv4Packet::protocolUdp, static_cast<uint16>(datagramLength));
		sum.Add(buffer.first(datagramLength));
		uint16 computedChecksum = sum.Finish();
		if (computedChecksum == noChecksum) {
			computedChecksum = transmittedZeroChecksum;
		}

		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 6, computedChecksum);
		return datagramLength;
	}


	// Writes the datagram with its length and checksum, and returns the number of bytes written. A datagram longer than 65535 bytes
	// returns outOfRange, and a buffer too short for it returns bufferOverflow; neither writes anything.
	Result<std::size_t> Encode(Ipv4Address sourceAddress, Ipv4Address destinationAddress, std::span<uint8> buffer) const {
		std::size_t datagramLength = headerSize + data.size();
		if (datagramLength > maximumDatagramSize) {
			return ResultStatus::outOfRange;
		}

		if (buffer.size() < datagramLength) {
			return ResultStatus::bufferOverflow;
		}

		CopyBytes(buffer.data() + headerSize, data.data(), data.size());
		return EncodeHeader(sourceAddress, destinationAddress, buffer, data.size());
	}
};


}
