# TCP/IP: codecs

The codecs of the stack that are not in the [TCP/IP](Readme.md) overview: the Internet checksum, the Ethernet frame, the IPv4 header and the UDP datagram. They are pure functions over bytes, with the rules of [Rules](Readme.md#rules). The ARP and ICMP codecs are in their sections of the [TCP/IP](Readme.md#arp) page. The last example decodes an echo request through all of them.

## Internet Checksum

`InternetChecksum` is the one's-complement sum of RFC 1071. `Add` takes the bytes in pieces of any length: an odd piece leaves its last byte pending, and the next piece completes the word. `Finish` returns the complement. A message that carries its own checksum verifies when `Finish` over all of it, the checksum included, is zero.

`Update` is the incremental form of RFC 1624 section 3, eqn. 3. After one 16-bit word changes, the new checksum follows from the old checksum and the two words, without the rest of the message. The IPv4 TTL is the use it is made for: the TTL and the protocol share a word.

```cpp
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Utilities/DataTypes.h>
#include <array>
#include <span>


// The checksum of the RFC 1071 example, 0001 F203 F4F5 F6F7, fed in two pieces that cut a word. It is 220D.
inline uint16 RfcExampleChecksum() {
	const std::array<uint8, 8> data = { 0x00, 0x01, 0xF2, 0x03, 0xF4, 0xF5, 0xF6, 0xF7 };
	TcpIp::InternetChecksum checksum;
	checksum.Add(std::span<const uint8>(data.data(), 3));
	checksum.Add(std::span<const uint8>(data.data() + 3, 5));
	return checksum.Finish();
}
```

## Ethernet Frame

`EthernetFrame` holds the destination and source as `MacAddress`, the EtherType, and the payload as a view. The EtherType constants are `etherTypeIpv4` (0x0800) and `etherTypeArp` (0x0806).

- `Decode` refuses a frame shorter than 14 bytes, and an EtherType below 0x0600, which is an IEEE 802.3 length field. The payload is the rest of the frame, padding included.
- `Encode` pads the frame with zeros to 60 bytes. The minimum data field of 46 bytes is RFC 894's, and the frame has no FCS. The [EthernetLink](../EthernetLink.md) contract accepts a 14-byte frame, so the padding is for the wire and not for the link.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A frame with a three-byte payload: encoded to the 60-byte minimum, then decoded. The payload that comes back is the 46 bytes after the
// header, the three bytes and the zero padding. Returns ok when the EtherType comes back as IPv4.
inline ResultStatus EthernetRoundTrip() {
	const std::array<uint8, 3> payload = { 0x01, 0x02, 0x03 };

	TcpIp::EthernetFrame frame;
	frame.destination = MacAddress{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } };
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	frame.payload = payload;

	std::array<uint8, 60> buffer{};
	Result<std::size_t> written = frame.Encode(buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::EthernetFrame> decoded = TcpIp::EthernetFrame::Decode(buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().etherType != TcpIp::EthernetFrame::etherTypeIpv4 || decoded.Value().payload.size() != 46) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## IPv4

`Ipv4Packet` decodes the RFC 791 header. It checks the version (4), the header length (at least five words, within the data), the total length (at least the header, and no more than the data) and the header checksum. Bytes after the total length are Ethernet padding and are not part of the payload.

The fields are the identification, the DF and MF flags, the fragment offset in 8-byte units, the TTL, the protocol, the two addresses, the options as a view, and the payload as a view. `IsFragment()` is true for MF set or a non-zero offset. Reassembly is not done, so the stack drops fragments.

`Encode` writes a five-word header with no options and the checksum computed. The type of service is not carried, so it is written as zero. The protocol constants are `protocolIcmp` (1), `protocolTcp` (6) and `protocolUdp` (17).

`AddPseudoHeader` adds the RFC 768 and RFC 9293 section 3.1 pseudo-header to a checksum: the two addresses, a zero byte, the protocol and the length. UDP and TCP both use it.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A datagram carrying the eight bytes of payload, encoded and decoded again. It has DF set and no options, and it is not a fragment.
inline ResultStatus Ipv4RoundTrip() {
	const std::array<uint8, 8> payload = { 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68 };

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x1C46;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolIcmp;
	datagram.source = Ipv4Address(192, 168, 1, 10);
	datagram.destination = Ipv4Address(192, 168, 1, 1);
	datagram.payload = payload;

	std::array<uint8, 28> buffer{};
	Result<std::size_t> written = datagram.Encode(buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::Ipv4Packet> decoded = TcpIp::Ipv4Packet::Decode(buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().IsFragment() || decoded.Value().payload.size() != payload.size()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## UDP

`UdpPacket` is the RFC 768 datagram: the two ports, the length, the checksum and the data view. The length is at least 8 and at most the IP payload length, which is the span `Decode` is given.

The checksum covers the IPv4 pseudo-header, so `Decode` and `Encode` take the source and destination addresses. A received checksum of zero means none was computed, and the datagram is accepted (RFC 768; RFC 1122 section 4.1.3.4). A computed checksum of zero is sent as 0xFFFF.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// A datagram from port 5000 to port 53 with the data "hi", encoded between two addresses and decoded again with the same addresses. The
// decode checks the pseudo-header, so the result is ok only when the checksum verifies.
inline ResultStatus UdpRoundTrip() {
	const std::array<uint8, 2> data = { 0x68, 0x69 };
	const Ipv4Address sourceAddress(10, 0, 0, 1);
	const Ipv4Address destinationAddress(10, 0, 0, 2);

	TcpIp::UdpPacket packet;
	packet.sourcePort = 5000;
	packet.destinationPort = 53;
	packet.data = data;

	std::array<uint8, 10> buffer{};
	Result<std::size_t> written = packet.Encode(sourceAddress, destinationAddress, buffer);
	if (written.IsErr()) {
		return written.Error();
	}

	Result<TcpIp::UdpPacket> decoded = TcpIp::UdpPacket::Decode(sourceAddress, destinationAddress, buffer);
	if (decoded.IsErr()) {
		return decoded.Error();
	}

	if (decoded.Value().destinationPort != 53 || decoded.Value().data.size() != data.size()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```

## Example: an Echo Request Through All Layers

This block builds an ICMP echo request, puts it in an IPv4 datagram and an Ethernet frame, and decodes the frame back the way a receiver does.

```cpp
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// Builds an echo request, wraps it in IPv4 and Ethernet, and decodes the frame back to the echo. Returns ok when the identifier and the
// data come back unchanged.
inline ResultStatus EchoRequestRoundTrip() {
	const std::array<uint8, 8> echoData = { 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68 };

	TcpIp::IcmpPacket request;
	request.type = TcpIp::IcmpPacket::typeEchoRequest;
	request.identifier = 0x1234;
	request.sequenceNumber = 1;
	request.data = echoData;

	std::array<uint8, 16> icmpBuffer{};
	Result<std::size_t> icmpSize = request.Encode(icmpBuffer);
	if (icmpSize.IsErr()) {
		return icmpSize.Error();
	}

	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x1C46;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolIcmp;
	datagram.source = Ipv4Address(192, 168, 1, 10);
	datagram.destination = Ipv4Address(192, 168, 1, 1);
	datagram.payload = std::span<const uint8>(icmpBuffer.data(), icmpSize.Value());

	std::array<uint8, 36> datagramBuffer{};
	Result<std::size_t> datagramSize = datagram.Encode(datagramBuffer);
	if (datagramSize.IsErr()) {
		return datagramSize.Error();
	}

	TcpIp::EthernetFrame frame;
	frame.destination = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x02 } };
	frame.source = MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 } };
	frame.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	frame.payload = std::span<const uint8>(datagramBuffer.data(), datagramSize.Value());

	// 14 + 36 bytes is padded to the 60-byte minimum, so the frame is 60 bytes.
	std::array<uint8, 60> frameBuffer{};
	Result<std::size_t> frameSize = frame.Encode(frameBuffer);
	if (frameSize.IsErr()) {
		return frameSize.Error();
	}

	Result<TcpIp::EthernetFrame> receivedFrame = TcpIp::EthernetFrame::Decode(std::span<const uint8>(frameBuffer.data(), frameSize.Value()));
	if (receivedFrame.IsErr()) {
		return receivedFrame.Error();
	}

	// The payload of the frame is 46 bytes, the datagram's total length cuts it to 36, and the echo is the datagram's payload.
	Result<TcpIp::Ipv4Packet> receivedDatagram = TcpIp::Ipv4Packet::Decode(receivedFrame.Value().payload);
	if (receivedDatagram.IsErr()) {
		return receivedDatagram.Error();
	}

	Result<TcpIp::IcmpPacket> receivedRequest = TcpIp::IcmpPacket::Decode(receivedDatagram.Value().payload);
	if (receivedRequest.IsErr()) {
		return receivedRequest.Error();
	}

	if (receivedRequest.Value().identifier != 0x1234 || receivedRequest.Value().data.size() != echoData.size()) {
		return ResultStatus::dataCorrupted;
	}

	return ResultStatus::ok;
}
```
