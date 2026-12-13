#pragma once
// The Ethernet II frame of RFC 894: a destination and a source MAC address, a two-byte EtherType, then the payload. The frame has no
// FCS, as the EthernetLink contract carries it. The payload of a decoded frame is a view into the frame, and the fields are views or
// values, so the frame's buffer must outlive the struct.
//
// Decode refuses a frame shorter than the 14-byte header with invalidData. A value below 0x0600 in the EtherType field is not an
// EtherType but the length of an IEEE 802.3 frame, and RFC 894 covers Ethernet II frames only, so the frame is refused with
// notSupported. Encode refuses that value in the same way.
//
// Encode pads the frame with zero bytes to 60 bytes, since the frame has no FCS: RFC 894 gives the minimum data field as 46 octets,
// padded with zeros when the data is shorter. The EthernetLink contract accepts a frame of 14 bytes, so the padding is for the wire
// and not for the link. A frame whose padded
// size does not fit the buffer is refused with bufferOverflow and nothing is written. Encode returns the number of bytes written.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Utilities/Buffer/CopyBytes.h>
#include <Utilities/Data/ByteOrderCodec.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


namespace TcpIp {


struct EthernetFrame {
	static constexpr std::size_t headerSize = 14;
	static constexpr std::size_t minimumFrameSize = 60;
	static constexpr uint16 minimumEtherType = 0x0600;
	static constexpr uint16 etherTypeIpv4 = 0x0800;
	static constexpr uint16 etherTypeArp = 0x0806;

	MacAddress destination;
	MacAddress source;
	uint16 etherType = 0U;
	std::span<const uint8> payload;


	// Reads the header and takes the rest of the frame as the payload. The bytes after the header are not checked, so the padding of
	// a short payload is part of it.
	static Result<EthernetFrame> Decode(std::span<const uint8> frame) {
		if (frame.size() < headerSize) {
			return ResultStatus::invalidData;
		}

		EthernetFrame result;
		result.destination = AddressCodec::GetMacAddress(frame, 0);
		result.source = AddressCodec::GetMacAddress(frame, 6);
		result.etherType = ByteOrderCodec::Get<uint16, ByteOrder::big>(frame, 12);
		if (result.etherType < minimumEtherType) {
			return ResultStatus::notSupported;
		}

		result.payload = frame.subspan(headerSize);
		return result;
	}


	// Writes the header in front of a payload that is already in buffer at headerSize, payloadLength bytes long, and zero-fills the padding from
	// the end of the payload to minimumFrameSize. The payload itself is not touched. Returns the frame's length. An EtherType below
	// minimumEtherType returns notSupported. A frame that does not fit the buffer returns bufferOverflow and writes nothing.
	Result<std::size_t> EncodeHeader(std::span<uint8> buffer, std::size_t payloadLength) const {
		if (etherType < minimumEtherType) {
			return ResultStatus::notSupported;
		}

		std::size_t frameSize = headerSize + payloadLength;
		if (frameSize < minimumFrameSize) {
			frameSize = minimumFrameSize;
		}

		if (buffer.size() < frameSize) {
			return ResultStatus::bufferOverflow;
		}

		AddressCodec::PutMacAddress(buffer, 0, destination);
		AddressCodec::PutMacAddress(buffer, 6, source);
		ByteOrderCodec::Put<uint16, ByteOrder::big>(buffer, 12, etherType);
		for (std::size_t index = headerSize + payloadLength; index < frameSize; index++) {
			buffer[index] = 0U;
		}

		return frameSize;
	}


	// Writes the header and the payload, padded to minimumFrameSize. An EtherType below minimumEtherType returns notSupported. A frame
	// that does not fit the buffer returns bufferOverflow and writes nothing.
	Result<std::size_t> Encode(std::span<uint8> buffer) const {
		Result<std::size_t> framed = EncodeHeader(buffer, payload.size());
		if (framed.IsErr()) {
			return framed.Error();
		}

		CopyBytes(buffer.data() + headerSize, payload.data(), payload.size());
		return framed.Value();
	}
};


}
