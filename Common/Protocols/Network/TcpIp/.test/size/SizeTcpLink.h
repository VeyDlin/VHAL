#pragma once
// The fake link of the TCP size programs. It offers the frames that a program gives it, one at a time, from the gateway to our address, and it
// keeps the source port and the sequence number of the last TCP segment the interface sent, so that a program can answer the SYN with a SYN,ACK
// of the right numbers. The frames the program offers are built with the codecs of the module (the segment, the IPv4 datagram and the Ethernet
// frame), which the interface uses too. The code of the program is in its row, and so is the code of these frames.
#include "SizeLink.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


// The random source of the TCP programs: a fixed word, so the secret of the connections is the same in each run.
inline uint32 SizeRandom() {
	return 0x11223344U;
}


// Our address and the gateway's, with the gateway's MAC address. The gateway is the peer of the programs.
inline Ipv4Address SizeOwnAddress() {
	return Ipv4Address(192, 168, 1, 10);
}


inline Ipv4Address SizeGatewayAddress() {
	return Ipv4Address(192, 168, 1, 1);
}


inline MacAddress SizeGatewayMac() {
	return MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
}


// The ARP reply of the gateway to our request: from its MAC and address to ours, padded to the 60-byte minimum frame. Its sender address is the
// gateway's, and its target is our address, so the interface learns the gateway and sends the SYN that waits for it.
inline constexpr std::array<uint8, 60> sizeArpReplyFromGateway = {
	0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B, 0x08, 0x06,
	0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B,
	0xC0, 0xA8, 0x01, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A, 0xC0, 0xA8, 0x01, 0x0A,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00
};


// A TCP segment with the given fields, no options and no data.
inline TcpIp::TcpSegment SizeSegment(uint16 sourcePort, uint16 destinationPort, uint32 sequence, uint32 acknowledgment, uint8 flags, uint16 window) {
	TcpIp::TcpSegment segment;
	segment.sourcePort = sourcePort;
	segment.destinationPort = destinationPort;
	segment.sequence = sequence;
	segment.acknowledgment = acknowledgment;
	segment.flags = flags;
	segment.window = window;
	return segment;
}


class SizeTcpLink : public EthernetLink {
private:
	std::array<uint8, EthernetLink::MaxFrameSize> offered{};
	std::size_t offeredLength = 0U;
	uint16 lastSourcePort = 0U;
	uint32 lastSequence = 0U;


public:
	uint16 LastSourcePort() const {
		return lastSourcePort;
	}


	uint32 LastSequence() const {
		return lastSequence;
	}


	// Offers a segment of the gateway as the next frame: it is put in an IPv4 datagram with TTL 64 and DF, in an Ethernet frame to our MAC.
	void OfferSegment(const TcpIp::TcpSegment& segment) {
		std::array<uint8, EthernetLink::MaxFrameSize> tcpBytes{};
		Result<std::size_t> tcpSize = segment.Encode(SizeGatewayAddress(), SizeOwnAddress(), tcpBytes);
		if (tcpSize.IsErr()) {
			return;
		}

		TcpIp::Ipv4Packet datagram;
		datagram.identification = 0x0300U;
		datagram.dontFragment = true;
		datagram.timeToLive = 64;
		datagram.protocol = TcpIp::Ipv4Packet::protocolTcp;
		datagram.source = SizeGatewayAddress();
		datagram.destination = SizeOwnAddress();
		datagram.payload = std::span<const uint8>(tcpBytes.data(), tcpSize.Value());
		std::array<uint8, EthernetLink::MaxFrameSize> ipBytes{};
		Result<std::size_t> ipSize = datagram.Encode(ipBytes);
		if (ipSize.IsErr()) {
			return;
		}

		TcpIp::EthernetFrame ethernet;
		ethernet.destination = GetMacAddress();
		ethernet.source = SizeGatewayMac();
		ethernet.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
		ethernet.payload = std::span<const uint8>(ipBytes.data(), ipSize.Value());
		Result<std::size_t> frameSize = ethernet.Encode(offered);
		if (frameSize.IsOk()) {
			offeredLength = frameSize.Value();
		}
	}


	// Offers a frame that the program has in place already, such as sizeArpReplyFromGateway.
	void OfferFrame(std::span<const uint8> frame) {
		std::size_t length = frame.size() < offered.size() ? frame.size() : offered.size();
		for (std::size_t index = 0U; index < length; index++) {
			offered[index] = frame[index];
		}

		offeredLength = length;
	}


	MacAddress GetMacAddress() const override {
		return MacAddress{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0A } };
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		return true;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		static_cast<void>(handler);
		return ResultStatus::ok;
	}


	// Keeps the source port and the sequence number of a TCP frame that the interface sent (IPv4 protocol 6 at byte 23, the ports at 34 and the
	// sequence number at 38 of the frame).
	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (frame.size() >= 54U && frame[12] == 0x08U && frame[13] == 0x00U && frame[23] == 6U) {
			lastSourcePort = static_cast<uint16>((static_cast<uint16>(frame[34]) << 8U) | static_cast<uint16>(frame[35]));
			lastSequence = (static_cast<uint32>(frame[38]) << 24U) | (static_cast<uint32>(frame[39]) << 16U) | (static_cast<uint32>(frame[40]) << 8U) | static_cast<uint32>(frame[41]);
		}

		return ResultStatus::ok;
	}


	std::span<const uint8> PeekFrame() override {
		return std::span<const uint8>(offered.data(), offeredLength);
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		static_cast<void>(frame);
		offeredLength = 0U;
		return ResultStatus::ok;
	}
};
