#include "Vectors.h"
#include <VhalCheck.h>
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The Ethernet II frame of RFC 894. The captured frames are the ones written by hand in Vectors.h, and the padding to 60 bytes is checked
// byte by byte.
using TcpIp::EthernetFrame;


// The status of a Result: ok, or the error it holds.
template<typename T>
static ResultStatus StatusOf(const Result<T>& result) {
	if (result.IsOk()) {
		return ResultStatus::ok;
	}

	return result.Error();
}


// A frame of 60 bytes with the echo request: the header fields are read from their bytes, the payload is the 46 bytes after the header
// (the 36-byte datagram and the 10 padding bytes), and the payload is a view into the frame.
static void DecodesACapturedFrame() {
	std::span<const uint8> frame(TcpIpVectors::ethernetEchoFrame.data(), TcpIpVectors::ethernetEchoFrame.size());
	Result<EthernetFrame> decoded = EthernetFrame::Decode(frame);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		const EthernetFrame& value = decoded.Value();
		VHAL_CHECK(value.destination == (MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 } }));
		VHAL_CHECK(value.source == (MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } }));
		VHAL_CHECK_EQ(value.etherType, EthernetFrame::etherTypeIpv4);
		VHAL_CHECK_EQ(value.payload.size(), 46);
		VHAL_CHECK(value.payload.data() == frame.data() + 14);
	}
}


// A payload of 36 bytes is padded to the 60-byte frame, and the encoded bytes are the captured frame exactly.
static void EncodesTheCapturedFrameByteExact() {
	std::span<const uint8> datagram(TcpIpVectors::ipv4EchoDatagram.data(), TcpIpVectors::ipv4EchoDatagram.size());
	EthernetFrame frame;
	frame.destination = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } };
	frame.etherType = EthernetFrame::etherTypeIpv4;
	frame.payload = datagram;

	std::array<uint8, 60> buffer{};
	Result<std::size_t> written = frame.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 60);
	VHAL_CHECK(buffer == TcpIpVectors::ethernetEchoFrame);
}


// The ARP request is 28 bytes, so the frame is 14 + 28 = 42 bytes, padded with 18 zeros to 60.
static void PadsAShortPayloadWithZeros() {
	std::span<const uint8> payload(TcpIpVectors::arpRequest.data(), TcpIpVectors::arpRequest.size());
	EthernetFrame frame;
	frame.destination = MacAddress{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
	frame.etherType = EthernetFrame::etherTypeArp;
	frame.payload = payload;

	std::array<uint8, 60> buffer{};
	Result<std::size_t> written = frame.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 60);
	VHAL_CHECK(buffer == TcpIpVectors::arpRequestFrame);
}


// A header with no payload is padded to 60 bytes: the 14 header bytes, then 46 zeros.
static void PadsAHeaderOnlyFrameToTheMinimum() {
	EthernetFrame frame;
	frame.destination = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } };
	frame.etherType = EthernetFrame::etherTypeIpv4;

	std::array<uint8, 64> buffer{};
	for (uint8& byte : buffer) {
		byte = 0xEE;
	}

	Result<std::size_t> written = frame.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 60);
	VHAL_CHECK_EQ(buffer[12], 0x08);
	VHAL_CHECK_EQ(buffer[14], 0x00);
	VHAL_CHECK_EQ(buffer[59], 0x00);
	VHAL_CHECK_EQ(buffer[60], 0xEE);
}


// A payload of 64 bytes is longer than the minimum, so the frame is 14 + 64 = 78 bytes and is not padded.
static void DoesNotPadAFrameAboveTheMinimum() {
	std::array<uint8, 64> payload{};
	for (std::size_t index = 0; index < payload.size(); index++) {
		payload[index] = static_cast<uint8>(index + 1);
	}

	EthernetFrame frame;
	frame.etherType = EthernetFrame::etherTypeIpv4;
	frame.payload = payload;

	std::array<uint8, 80> buffer{};
	Result<std::size_t> written = frame.Encode(buffer);
	VHAL_CHECK_EQ(StatusOf(written), ResultStatus::ok);
	VHAL_CHECK_EQ(written.Value(), 78);
	VHAL_CHECK_EQ(buffer[14], 0x01);
	VHAL_CHECK_EQ(buffer[77], 0x40);
	VHAL_CHECK_EQ(buffer[78], 0x00);
}


// A frame of exactly 14 bytes is a valid frame with an empty payload: the lower bound of the header rule.
static void AcceptsAFrameOfExactlyTheHeaderSize() {
	std::array<uint8, 14> frame = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08, 0x00 };
	Result<EthernetFrame> decoded = EthernetFrame::Decode(frame);
	VHAL_CHECK_EQ(StatusOf(decoded), ResultStatus::ok);
	if (decoded.IsOk()) {
		VHAL_CHECK(decoded.Value().payload.empty());
	}
}


// A frame shorter than the 14-byte header is refused, at 13 bytes and at none.
static void RefusesAFrameShorterThanTheHeader() {
	std::array<uint8, 13> shortFrame = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08 };
	VHAL_CHECK_EQ(StatusOf(EthernetFrame::Decode(shortFrame)), ResultStatus::invalidData);

	std::span<const uint8> empty;
	VHAL_CHECK_EQ(StatusOf(EthernetFrame::Decode(empty)), ResultStatus::invalidData);
}


// A value below 0x0600 in the EtherType field is an IEEE 802.3 length, which these codecs do not handle: 0x05DC is refused, 0x05FF is
// refused, and 0x0600 is the first EtherType.
static void RefusesAnIeee8023LengthField() {
	std::array<uint8, 60> frame = TcpIpVectors::ethernetEchoFrame;

	frame[12] = 0x05;
	frame[13] = 0xDC;
	VHAL_CHECK_EQ(StatusOf(EthernetFrame::Decode(frame)), ResultStatus::notSupported);

	frame[12] = 0x05;
	frame[13] = 0xFF;
	VHAL_CHECK_EQ(StatusOf(EthernetFrame::Decode(frame)), ResultStatus::notSupported);

	frame[12] = 0x06;
	frame[13] = 0x00;
	VHAL_CHECK_EQ(StatusOf(EthernetFrame::Decode(frame)), ResultStatus::ok);
}


// Encode refuses the same EtherType, and writes nothing.
static void EncodeRefusesAnIeee8023LengthFieldAndWritesNothing() {
	std::array<uint8, 16> payload{};
	EthernetFrame frame;
	frame.etherType = 0x05DC;
	frame.payload = payload;

	std::array<uint8, 80> buffer{};
	for (uint8& byte : buffer) {
		byte = 0xEE;
	}

	VHAL_CHECK_EQ(StatusOf(frame.Encode(buffer)), ResultStatus::notSupported);
	VHAL_CHECK(buffer[0] == 0xEE && buffer[79] == 0xEE);
}


// A buffer that is one byte short of the padded frame returns bufferOverflow and is not written. A buffer of exactly 60 bytes works.
static void EncodeRefusesAShortBufferAndWritesNothing() {
	EthernetFrame frame;
	frame.etherType = EthernetFrame::etherTypeIpv4;
	std::span<const uint8> datagram(TcpIpVectors::ipv4EchoDatagram.data(), TcpIpVectors::ipv4EchoDatagram.size());
	frame.payload = datagram;

	std::array<uint8, 59> shortBuffer{};
	for (uint8& byte : shortBuffer) {
		byte = 0xEE;
	}

	VHAL_CHECK_EQ(StatusOf(frame.Encode(shortBuffer)), ResultStatus::bufferOverflow);
	VHAL_CHECK(shortBuffer[0] == 0xEE && shortBuffer[58] == 0xEE);

	std::array<uint8, 60> fullBuffer{};
	VHAL_CHECK_EQ(StatusOf(frame.Encode(fullBuffer)), ResultStatus::ok);
}


int main() {
	DecodesACapturedFrame();
	EncodesTheCapturedFrameByteExact();
	PadsAShortPayloadWithZeros();
	PadsAHeaderOnlyFrameToTheMinimum();
	DoesNotPadAFrameAboveTheMinimum();
	AcceptsAFrameOfExactlyTheHeaderSize();
	RefusesAFrameShorterThanTheHeader();
	RefusesAnIeee8023LengthField();
	EncodeRefusesAnIeee8023LengthFieldAndWritesNothing();
	EncodeRefusesAShortBufferAndWritesNothing();
	return VhalCheck::Finish("TestEthernetFrame");
}
