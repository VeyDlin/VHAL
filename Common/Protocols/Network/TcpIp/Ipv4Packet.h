#pragma once
// The IPv4 datagram of RFC 791 section 3.1: a header of 20 to 60 bytes, then the payload. Decode checks the rules of the header that
// RFC 791 states: the version is 4, the header length is at least 5 words and fits the data, the total length is at least the header
// and no more than the data, and the header checksum verifies. A version other than 4 returns notSupported. Any other rule returns
// invalidData, except the checksum, which returns checksumMismatch.
//
// The total length is what makes the payload. Bytes after the total length are Ethernet padding, which RFC 894 says is not part of the
// IP datagram and is not counted in its total length, and Decode ignores them: the payload is exactly the total length minus the
// header.
//
// The fragment fields are decoded and exposed. A datagram with MF set, or with a fragment offset that is not zero, is a fragment:
// IsFragment() reports it. Reassembly is not done here. The fields of a decoded datagram are views or values: the options and the
// payload are views into the datagram, which must outlive the struct.
//
// Encode writes a header of five words with no options (RFC 791 section 3.1 with IHL 5), computes the header checksum, and copies the
// payload. A datagram with options cannot be encoded yet, and returns notSupported. The type of service is not carried: Encode writes 0.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


namespace TcpIp {


struct Ipv4Packet {
	static constexpr std::size_t minimumHeaderSize = 20;
	static constexpr std::size_t maximumTotalSize = 65535;
	static constexpr uint8 protocolIcmp = 1;
	static constexpr uint8 protocolTcp = 6;
	static constexpr uint8 protocolUdp = 17;
	static constexpr uint16 dontFragmentFlag = 0x4000;
	static constexpr uint16 moreFragmentsFlag = 0x2000;
	static constexpr uint16 maximumFragmentOffset = 0x1FFF;

	uint16 identification = 0U;
	bool dontFragment = false;
	bool moreFragments = false;
	uint16 fragmentOffset = 0U;
	uint8 timeToLive = 0U;
	uint8 protocol = 0U;
	Ipv4Address source;
	Ipv4Address destination;
	std::span<const uint8> options;
	std::span<const uint8> payload;


	// True when the datagram is one fragment of a larger one: MF is set, or the fragment offset is not zero (RFC 791 section 3.1).
	bool IsFragment() const {
		return moreFragments || fragmentOffset != 0;
	}


	// Adds the IPv4 pseudo-header of RFC 768 and RFC 9293 section 3.1 to a checksum: the source address, the destination address, a zero
	// byte, the protocol and the length of the transport header and data. The UDP and TCP checksums start from it.
	static void AddPseudoHeader(
		InternetChecksum& checksum,
		Ipv4Address sourceAddress,
		Ipv4Address destinationAddress,
		uint8 protocolNumber,
		uint16 length)
	{
		std::array<uint8, 12> pseudoHeader{};
		AddressCodec::PutIpv4Address(pseudoHeader, 0, sourceAddress);
		AddressCodec::PutIpv4Address(pseudoHeader, 4, destinationAddress);
		pseudoHeader[8] = 0U;
		pseudoHeader[9] = protocolNumber;
		ByteOrderCodec::Put<uint16, ByteOrder::big>(pseudoHeader, 10, length);
		checksum.Add(pseudoHeader);
	}


	static Result<Ipv4Packet> Decode(std::span<const uint8> datagram) {
		if (datagram.size() < minimumHeaderSize) {
			return ResultStatus::invalidData;
		}

		uint8 versionNumber = static_cast<uint8>(datagram[0] >> 4U);
		if (versionNumber != 4) {
			return ResultStatus::notSupported;
		}

		uint8 headerWords = static_cast<uint8>(datagram[0] & 0x0FU);
		if (headerWords < 5) {
			return ResultStatus::invalidData;
		}

		std::size_t headerSize = static_cast<std::size_t>(headerWords) * 4U;
		if (headerSize > datagram.size()) {
			return ResultStatus::invalidData;
		}

		std::size_t totalLength = ByteOrderCodec::Get<uint16, ByteOrder::big>(datagram, 2);
		if (totalLength < headerSize || totalLength > datagram.size()) {
			return ResultStatus::invalidData;
		}

		InternetChecksum headerChecksum;
		headerChecksum.Add(datagram.first(headerSize));
		if (headerChecksum.Finish() != 0) {
			return ResultStatus::checksumMismatch;
		}

		Ipv4Packet result;
		result.identification = ByteOrderCodec::Get<uint16, ByteOrder::big>(datagram, 4);
		uint16 flagsAndOffset = ByteOrderCodec::Get<uint16, ByteOrder::big>(datagram, 6);
		result.dontFragment = (flagsAndOffset & dontFragmentFlag) != 0;
		result.moreFragments = (flagsAndOffset & moreFragmentsFlag) != 0;
		result.fragmentOffset = static_cast<uint16>(flagsAndOffset & maximumFragmentOffset);
		result.timeToLive = datagram[8];
		result.protocol = datagram[9];
		result.source = AddressCodec::GetIpv4Address(datagram, 12);
		result.destination = AddressCodec::GetIpv4Address(datagram, 16);
		result.options = datagram.subspan(minimumHeaderSize, headerSize - minimumHeaderSize);
		result.payload = datagram.subspan(headerSize, totalLength - headerSize);
		return result;
	}


	// Checks the fields that the header is built from, for a payload of payloadLength bytes. Options that are set return notSupported, a
	// fragment offset above 0x1FFF and a datagram above 65535 bytes return outOfRange.
	ResultStatus CheckHeader(std::size_t payloadLength) const {
		if (!options.empty()) {
			return ResultStatus::notSupported;
		}

		if (fragmentOffset > maximumFragmentOffset) {
			return ResultStatus::outOfRange;
		}

		if (minimumHeaderSize + payloadLength > maximumTotalSize) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}


	// Writes the 20-byte header at the start of buffer, for a payload of payloadLength bytes that is already in place right after it. The
	// payload is not touched, and the caller checks that the datagram fits its buffer. Returns minimumHeaderSize. A buffer shorter than the
	// header returns bufferOverflow and writes nothing.
	Result<std::size_t> EncodeHeader(std::span<uint8> buffer, std::size_t payloadLength) const {
		ResultStatus status = CheckHeader(payloadLength);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (buffer.size() < minimumHeaderSize) {
			return ResultStatus::bufferOverflow;
		}

		std::size_t totalLength = minimumHeaderSize + payloadLength;
		uint16 flagsAndOffset = fragmentOffset;
		if (dontFragment) {
			flagsAndOffset = static_cast<uint16>(flagsAndOffset | dontFragmentFlag);
		}

		if (moreFragments) {
			flagsAndOffset = static_cast<uint16>(flagsAndOffset | moreFragmentsFlag);
		}

		buffer[0] = 0x45U;
		buffer[1] = 0U;
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 2, static_cast<uint16>(totalLength));
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 4, identification);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 6, flagsAndOffset);
		buffer[8] = timeToLive;
		buffer[9] = protocol;
		buffer[10] = 0U;
		buffer[11] = 0U;
		AddressCodec::PutIpv4Address(buffer, 12, source);
		AddressCodec::PutIpv4Address(buffer, 16, destination);

		InternetChecksum headerChecksum;
		headerChecksum.Add(buffer.first(minimumHeaderSize));
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 10, headerChecksum.Finish());
		return minimumHeaderSize;
	}


	// Writes the header and the payload, with IHL 5 and the checksum computed. Returns the number of bytes written. Options that are
	// set return notSupported. A payload that makes the datagram longer than 65535 bytes returns outOfRange, and a buffer too short
	// for the datagram returns bufferOverflow; neither writes anything. A fragmentOffset above 0x1FFF returns outOfRange.
	Result<std::size_t> Encode(std::span<uint8> buffer) const {
		ResultStatus status = CheckHeader(payload.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t totalLength = minimumHeaderSize + payload.size();
		if (buffer.size() < totalLength) {
			return ResultStatus::bufferOverflow;
		}

		Result<std::size_t> header = EncodeHeader(buffer, payload.size());
		if (header.IsErr()) {
			return header.Error();
		}

		CopyBytes(buffer.data() + minimumHeaderSize, payload.data(), payload.size());
		return totalLength;
	}
};


}
