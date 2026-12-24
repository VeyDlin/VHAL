#pragma once
// The far end of a link for the socket port tests: a peer host at addressB that answers ARP for its address, and answers the TCP segments and
// the UDP datagrams of the client through rules that the test gives. A client frame is answered inside SendFrame, so the answer waits in the
// receive queue of this end, and the stack takes it at its next poll: the peer answers while the port waits. A test may also speak at any time
// with Reply and ReplyDatagram, as a peer that sends first does. The peer keeps the sequence numbers of its own stream: SND.NXT advances by what
// it sends, and RCV.NXT by the in-order bytes and the FIN of the client.
#include "TcpInterfaceTestSupport.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/ArpPacket.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>


class ScriptedPeerLink;


// Called for each TCP segment the client sends, after the peer has taken its sequence numbers. The rule answers through Reply().
using TcpRule = void (*)(ScriptedPeerLink& peer, const TcpIp::TcpSegment& seen);


// Called for each UDP datagram the client sends, with its ports and its data. The rule answers through ReplyDatagram().
using UdpRule = void (*)(ScriptedPeerLink& peer, uint16 sourcePort, uint16 destinationPort, std::span<const uint8> data);


class ScriptedPeerLink : public EthernetLink {
public:
	static constexpr std::size_t queueDepth = 16;
	static constexpr uint16 servicePort = 80U;


private:
	MacAddress ownMac{};
	MacAddress peerMac{ { 0x02, 0x00, 0x00, 0x00, 0x00, 0x0B } };
	Ipv4Address peerAddress = InterfaceTest::addressB;
	MacAddress clientMac{};
	Ipv4Address clientAddress{};
	uint16 clientPort = 0U;
	uint32 peerNext = 0x20000000U;
	uint32 clientNext = 0U;
	uint16 window = 65535U;
	uint16 maximumSegmentSize = 0U;
	uint16 identification = 0x0500U;
	bool up = true;
	TcpRule tcpRule = nullptr;
	UdpRule udpRule = nullptr;
	std::array<InterfaceTest::TestFrame, queueDepth> queue{};
	std::size_t queueHead = 0U;
	std::size_t queueCount = 0U;
	std::size_t segmentsSeen = 0U;
	std::size_t datagramsSeen = 0U;
	LinkStateDelegate stateHandler{};


public:
	explicit ScriptedPeerLink(MacAddress own) : ownMac(own), clientMac(own) {
	}


	void SetTcpRule(TcpRule rule) {
		tcpRule = rule;
	}


	void SetUdpRule(UdpRule rule) {
		udpRule = rule;
	}


	// The window the peer advertises from now on.
	void SetWindow(uint16 value) {
		window = value;
	}


	// The MSS option of the peer's SYN,ACK: 0 sends none.
	void SetMaximumSegmentSize(uint16 value) {
		maximumSegmentSize = value;
	}


	void SetUp(bool state) {
		up = state;
	}


	// Sends a segment from the service port to the client's port, with the peer's sequence number and an acknowledgment of the client's stream.
	// SND.NXT advances by the data and by the SYN and FIN flags.
	void Reply(uint8 flags, std::span<const uint8> data) {
		TcpIp::TcpSegment segment = InterfaceTest::MakeSegment(servicePort, clientPort, peerNext, clientNext, flags, window);
		segment.data = data;
		if ((flags & InterfaceTest::tcpSyn) != 0U) {
			segment.maximumSegmentSize = maximumSegmentSize;
		}

		EnqueueFrame(InterfaceTest::PeerSegment(peerMac, clientMac, peerAddress, clientAddress, segment, identification));
		identification = static_cast<uint16>(identification + 1U);
		peerNext = peerNext + static_cast<uint32>(data.size());
		if ((flags & InterfaceTest::tcpSyn) != 0U) {
			peerNext = peerNext + 1U;
		}

		if ((flags & InterfaceTest::tcpFin) != 0U) {
			peerNext = peerNext + 1U;
		}
	}


	// Sends a datagram from sourcePort of the peer to destinationPort of the client.
	void ReplyDatagram(uint16 sourcePort, uint16 destinationPort, std::span<const uint8> data) {
		std::array<uint8, EthernetLink::MaxFrameSize> udpBytes{};
		TcpIp::UdpPacket packet;
		packet.sourcePort = sourcePort;
		packet.destinationPort = destinationPort;
		for (std::size_t index = 0U; index < data.size(); index++) {
			udpBytes[TcpIp::UdpPacket::headerSize + index] = data[index];
		}

		Result<std::size_t> udpSize = packet.EncodeHeader(peerAddress, clientAddress, udpBytes, data.size());
		if (udpSize.IsErr()) {
			return;
		}

		std::array<uint8, EthernetLink::MaxFrameSize> ipBytes{};
		TcpIp::Ipv4Packet datagram;
		datagram.identification = identification;
		datagram.timeToLive = 64;
		datagram.protocol = TcpIp::Ipv4Packet::protocolUdp;
		datagram.source = peerAddress;
		datagram.destination = clientAddress;
		datagram.payload = std::span<const uint8>(udpBytes.data(), udpSize.Value());
		Result<std::size_t> ipSize = datagram.Encode(ipBytes);
		if (ipSize.IsErr()) {
			return;
		}

		identification = static_cast<uint16>(identification + 1U);
		TcpIp::EthernetFrame ethernet;
		ethernet.destination = clientMac;
		ethernet.source = peerMac;
		ethernet.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
		ethernet.payload = std::span<const uint8>(ipBytes.data(), ipSize.Value());
		std::array<uint8, EthernetLink::MaxFrameSize> frameBytes{};
		Result<std::size_t> frameSize = ethernet.Encode(frameBytes);
		if (frameSize.IsErr()) {
			return;
		}

		EnqueueBytes(std::span<const uint8>(frameBytes.data(), frameSize.Value()));
	}


	// The number of TCP segments that the client has sent to the peer.
	std::size_t SegmentsSeen() const {
		return segmentsSeen;
	}


	std::size_t DatagramsSeen() const {
		return datagramsSeen;
	}


	// The next byte the peer expects from the client.
	uint32 ClientNext() const {
		return clientNext;
	}


	MacAddress GetMacAddress() const override {
		return ownMac;
	}


	uint16 GetMtu() const override {
		return EthernetLink::DefaultMtu;
	}


	bool IsLinkUp() const override {
		return up;
	}


	ResultStatus SetLinkStateHandler(LinkStateDelegate handler) override {
		stateHandler = handler;
		return ResultStatus::ok;
	}


	ResultStatus SendFrame(std::span<const uint8> frame) override {
		if (!up) {
			return ResultStatus::notReady;
		}

		Result<TcpIp::EthernetFrame> ethernet = TcpIp::EthernetFrame::Decode(frame);
		if (ethernet.IsErr()) {
			return ResultStatus::ok;
		}

		if (ethernet.Value().etherType == TcpIp::EthernetFrame::etherTypeArp) {
			HandleArp(ethernet.Value());
		} else if (ethernet.Value().etherType == TcpIp::EthernetFrame::etherTypeIpv4) {
			HandleIpv4(ethernet.Value());
		}

		return ResultStatus::ok;
	}


	std::span<const uint8> PeekFrame() override {
		if (queueCount == 0U) {
			return {};
		}

		const InterfaceTest::TestFrame& head = queue[queueHead];
		return head.View();
	}


	ResultStatus ReleaseFrame(std::span<const uint8> frame) override {
		if (queueCount == 0U) {
			return ResultStatus::notFound;
		}

		const InterfaceTest::TestFrame& head = queue[queueHead];
		if (frame.data() != head.bytes.data() || frame.size() != head.length) {
			return ResultStatus::invalidParameter;
		}

		queueHead = (queueHead + 1U) % queueDepth;
		queueCount--;
		return ResultStatus::ok;
	}


private:
	void HandleArp(const TcpIp::EthernetFrame& ethernet) {
		Result<TcpIp::ArpPacket> arp = TcpIp::ArpPacket::Decode(ethernet.payload);
		if (arp.IsErr()) {
			return;
		}

		if (arp.Value().operation != TcpIp::ArpPacket::operationRequest || arp.Value().targetAddress != peerAddress) {
			return;
		}

		clientMac = arp.Value().senderMacAddress;
		clientAddress = arp.Value().senderAddress;
		std::array<uint8, 60> reply = InterfaceTest::ArpReplyFrame(peerMac, peerAddress, clientMac, clientAddress);
		EnqueueBytes(std::span<const uint8>(reply.data(), reply.size()));
	}


	void HandleIpv4(const TcpIp::EthernetFrame& ethernet) {
		Result<TcpIp::Ipv4Packet> datagram = TcpIp::Ipv4Packet::Decode(ethernet.payload);
		if (datagram.IsErr() || datagram.Value().destination != peerAddress) {
			return;
		}

		clientMac = ethernet.source;
		clientAddress = datagram.Value().source;
		if (datagram.Value().protocol == TcpIp::Ipv4Packet::protocolTcp) {
			Result<TcpIp::TcpSegment> segment = TcpIp::TcpSegment::Decode(datagram.Value().source, datagram.Value().destination, datagram.Value().payload);
			if (segment.IsOk()) {
				HandleTcp(segment.Value());
			}
		} else if (datagram.Value().protocol == TcpIp::Ipv4Packet::protocolUdp) {
			Result<TcpIp::UdpPacket> udp = TcpIp::UdpPacket::Decode(datagram.Value().source, datagram.Value().destination, datagram.Value().payload);
			if (udp.IsOk()) {
				datagramsSeen++;
				if (udpRule != nullptr) {
					udpRule(*this, udp.Value().sourcePort, udp.Value().destinationPort, udp.Value().data);
				}
			}
		}
	}


	void HandleTcp(const TcpIp::TcpSegment& seen) {
		segmentsSeen++;
		clientPort = seen.sourcePort;
		if ((seen.flags & InterfaceTest::tcpSyn) != 0U) {
			clientNext = seen.sequence + 1U;
		} else if (seen.sequence == clientNext) {
			clientNext = clientNext + static_cast<uint32>(seen.data.size());
			if ((seen.flags & InterfaceTest::tcpFin) != 0U) {
				clientNext = clientNext + 1U;
			}
		}

		if (tcpRule != nullptr) {
			tcpRule(*this, seen);
		}
	}


	void EnqueueFrame(const InterfaceTest::TestFrame& frame) {
		if (frame.length == 0U) {
			return;
		}

		EnqueueBytes(frame.View());
	}


	void EnqueueBytes(std::span<const uint8> bytes) {
		if (queueCount == queueDepth || bytes.size() > EthernetLink::MaxFrameSize) {
			return;
		}

		InterfaceTest::TestFrame& slot = queue[(queueHead + queueCount) % queueDepth];
		for (std::size_t index = 0U; index < bytes.size(); index++) {
			slot.bytes[index] = bytes[index];
		}

		slot.length = bytes.size();
		queueCount++;
	}
};
