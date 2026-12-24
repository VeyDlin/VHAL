#pragma once
// The support of the TCP interface tests: the builders on the simulated clock, a random source that counts its calls, the frames that a
// test injects as a peer, and the reads of the frames a link sent. The peer's frames are built with the codecs of the module, whose own tests
// check their bytes. The frames of the interface that are checked byte for byte come from TcpInterfaceVectors.h, which the script
// gen_vectors.py writes from the RFCs without this code.
#include "InterfaceTestSupport.h"
#include "SimulatedLink.h"
#include "TcpInterfaceVectors.h"
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <cstdlib>
#include <vector>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Protocols/Network/TcpIp/Interface.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/InternetChecksum.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>


namespace InterfaceTest {


// The random source of the TCP tests. It returns the same word each time, so the secret and the ports are fixed, and it counts its calls, so
// that a test can see when the first connection draws it (the builder's Random(), not the constructor).
inline uint32 tcpRandomCalls = 0U;


inline uint32 TcpTestRandom() {
	tcpRandomCalls++;
	return 0x11223344U;
}


// Gives each block from malloc and frees it at once. The live blocks are kept in a list. A request above limit is refused, and so is every request
// while refusing is set, which is how a test makes an allocator that is out of memory. A release of a pointer that is not live frees nothing and is
// counted in invalidReleases. The sizes and the alignments of the requests are kept, so a test can read what the rings asked for.
class CountingPinnedAllocator : public Memory::IPinnedAllocator {
public:
	std::size_t limit = 1000000U;
	bool refusing = false;
	std::size_t refusals = 0U;
	std::size_t invalidReleases = 0U;
	std::vector<std::size_t> requestedSizes;
	std::vector<std::size_t> requestedAlignments;
	std::vector<void*> live;


	void* AllocatePinned(std::size_t size, std::size_t alignment) override {
		requestedSizes.push_back(size);
		requestedAlignments.push_back(alignment);
		if (refusing || live.size() >= limit) {
			refusals++;
			return nullptr;
		}

		void* block = std::malloc(size);
		if (block == nullptr) {
			refusals++;
			return nullptr;
		}

		live.push_back(block);
		return block;
	}


	void ReleasePinned(void* data) override {
		if (data == nullptr) {
			return;
		}

		for (std::size_t index = 0U; index < live.size(); index++) {
			if (live[index] == data) {
				live[index] = live.back();
				live.pop_back();
				std::free(data);
				return;
			}
		}

		invalidReleases++;
	}
};


// The builders of the TCP tests. Each one is a named function, as the builder of InterfaceTestSupport.h, so the classes below are not built from
// a lambda in a header.
inline constexpr auto BuildTcpOne() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp();
}


inline constexpr auto BuildTcpTwo() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U);
}


inline constexpr auto BuildTcpFour() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U);
}


inline constexpr auto BuildTcpStatistics() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp().Statistics();
}


inline constexpr auto BuildTcpWithUdp() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp().Udp(2U).ArpPending(2U);
}


inline constexpr auto BuildNoTcpStatistics() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Statistics();
}


// Four connections and two listeners, with the counters: the backlog of a listener is 2, so the third SYN finds no room.
inline constexpr auto BuildTcpListeners() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(4U).TcpListeners(2U).Statistics();
}


// Two connections and one listener, as an application that serves one port uses it.
inline constexpr auto BuildTcpOneListener() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(2U).TcpListeners(1U);
}


// One connection without the TIME-WAIT table: a slot in TIME-WAIT waits for its own 2 MSL, as it did before the table existed.
inline constexpr auto BuildTcpOneWithoutTimeWait() {
	return TcpIp::InterfaceBuilder().Clock<&SimulatedNowMs>().Random<&TcpTestRandom>().Tcp(1U).TcpTimeWait(0U);
}


using TcpInterfaceOne = TcpIp::Interface<&BuildTcpOne>;
using TcpInterfaceOneWithoutTimeWait = TcpIp::Interface<&BuildTcpOneWithoutTimeWait>;
using TcpInterfaceTwo = TcpIp::Interface<&BuildTcpTwo>;
using TcpInterfaceFour = TcpIp::Interface<&BuildTcpFour>;
using TcpInterfaceStatistics = TcpIp::Interface<&BuildTcpStatistics>;
using TcpInterfaceWithUdp = TcpIp::Interface<&BuildTcpWithUdp>;
using NoTcpInterfaceStatistics = TcpIp::Interface<&BuildNoTcpStatistics>;
using TcpInterfaceListeners = TcpIp::Interface<&BuildTcpListeners>;
using TcpInterfaceOneListener = TcpIp::Interface<&BuildTcpOneListener>;


// The MAC address of the group 01:00:5E:00:00:01 (a multicast address, RFC 1112 section 6.4), used as a source that no reply may go to.
inline constexpr MacAddress groupMac{ { 0x01, 0x00, 0x5E, 0x00, 0x00, 0x01 } };

// The peer of the scripted tests: the address and the MAC address of host B, as the other tests have them.
inline constexpr uint16 peerPort = 80U;

// The TCP flags of RFC 9293 section 3.1, as the codec names them.
inline constexpr uint8 tcpFin = TcpIp::TcpSegment::flagFin;
inline constexpr uint8 tcpSyn = TcpIp::TcpSegment::flagSyn;
inline constexpr uint8 tcpRst = TcpIp::TcpSegment::flagReset;
inline constexpr uint8 tcpPsh = TcpIp::TcpSegment::flagPush;
inline constexpr uint8 tcpAck = TcpIp::TcpSegment::flagAcknowledge;


// A frame as a test keeps it: its bytes and their length.
struct TestFrame {
	std::array<uint8, EthernetLink::MaxFrameSize> bytes{};
	std::size_t length = 0U;


	std::span<const uint8> View() const {
		return std::span<const uint8>(bytes.data(), length);
	}
};


// The big-endian fields of a frame, read at offset (RFC 791 and RFC 793 are big-endian).
inline uint16 ReadBe16(std::span<const uint8> bytes, std::size_t offset) {
	return static_cast<uint16>((static_cast<uint16>(bytes[offset]) << 8U) | static_cast<uint16>(bytes[offset + 1U]));
}


inline uint32 ReadBe32(std::span<const uint8> bytes, std::size_t offset) {
	return (static_cast<uint32>(ReadBe16(bytes, offset)) << 16U) | static_cast<uint32>(ReadBe16(bytes, offset + 2U));
}


// The TCP fields of a frame without options in the IPv4 header: the frame's TCP header starts at byte 34 (14 Ethernet bytes, 20 IPv4 bytes).
inline uint16 SentSourcePort(const SimulatedLink& link, std::size_t index) {
	return ReadBe16(link.SentFrame(index), 34U);
}


inline uint16 SentDestinationPort(const SimulatedLink& link, std::size_t index) {
	return ReadBe16(link.SentFrame(index), 36U);
}


inline uint32 SentSequence(const SimulatedLink& link, std::size_t index) {
	return ReadBe32(link.SentFrame(index), 38U);
}


inline uint32 SentAcknowledgment(const SimulatedLink& link, std::size_t index) {
	return ReadBe32(link.SentFrame(index), 42U);
}


inline uint8 SentFlags(const SimulatedLink& link, std::size_t index) {
	return link.SentFrame(index)[47];
}


inline uint16 SentWindow(const SimulatedLink& link, std::size_t index) {
	return ReadBe16(link.SentFrame(index), 48U);
}


// The IPv4 protocol number of a frame that carries IPv4 (byte 23 of the frame).
inline uint8 SentProtocol(const SimulatedLink& link, std::size_t index) {
	return link.SentFrame(index)[23];
}


// True when frame index of the link is an IPv4 frame that carries TCP.
inline bool SentIsTcp(const SimulatedLink& link, std::size_t index) {
	std::span<const uint8> frame = link.SentFrame(index);
	return EtherTypeOf(frame) == 0x0800U && frame.size() >= 34U && frame[23] == 6U;
}


// The number of frames in the sent log that carry TCP, among the last logDepth ones. The test keeps its counts below logDepth.
inline std::size_t CountSentTcp(const SimulatedLink& link) {
	std::size_t count = 0U;
	std::size_t total = link.SentCount();
	std::size_t first = total > SimulatedLink::logDepth ? total - SimulatedLink::logDepth : 0U;
	for (std::size_t index = first; index < total; index++) {
		if (SentIsTcp(link, index)) {
			count++;
		}
	}

	return count;
}


// Takes every frame that waits on a link, as a peer host would, and returns how many it took.
inline std::size_t DrainWire(SimulatedLink& wire) {
	std::size_t count = 0U;
	for (;;) {
		std::span<const uint8> frame = wire.PeekFrame();
		if (frame.empty()) {
			return count;
		}

		if (wire.ReleaseFrame(frame) != ResultStatus::ok) {
			return count;
		}

		count++;
	}
}


// A TCP segment with the given fields, no options and no data.
inline TcpIp::TcpSegment MakeSegment(uint16 sourcePort, uint16 destinationPort, uint32 sequence, uint32 acknowledgment, uint8 flags, uint16 window) {
	TcpIp::TcpSegment segment;
	segment.sourcePort = sourcePort;
	segment.destinationPort = destinationPort;
	segment.sequence = sequence;
	segment.acknowledgment = acknowledgment;
	segment.flags = flags;
	segment.window = window;
	return segment;
}


// A frame from a peer: the segment in an IPv4 datagram with TTL 64 and DF, in an Ethernet frame padded to 60 bytes. The source and the
// destination of the segment are the addresses of the datagram. Returns a frame of length 0 when the codecs refuse it, which no test expects.
inline TestFrame PeerSegment(MacAddress sourceMac, MacAddress destinationMac, Ipv4Address sourceAddress, Ipv4Address destinationAddress, const TcpIp::TcpSegment& segment, uint16 identification) {
	TestFrame frame;
	std::array<uint8, EthernetLink::MaxFrameSize> tcpBytes{};
	Result<std::size_t> tcpSize = segment.Encode(sourceAddress, destinationAddress, tcpBytes);
	if (tcpSize.IsErr()) {
		return frame;
	}

	TcpIp::Ipv4Packet datagram;
	datagram.identification = identification;
	datagram.dontFragment = true;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolTcp;
	datagram.source = sourceAddress;
	datagram.destination = destinationAddress;
	datagram.payload = std::span<const uint8>(tcpBytes.data(), tcpSize.Value());
	std::array<uint8, EthernetLink::MaxFrameSize> ipBytes{};
	Result<std::size_t> ipSize = datagram.Encode(ipBytes);
	if (ipSize.IsErr()) {
		return frame;
	}

	TcpIp::EthernetFrame ethernet;
	ethernet.destination = destinationMac;
	ethernet.source = sourceMac;
	ethernet.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	ethernet.payload = std::span<const uint8>(ipBytes.data(), ipSize.Value());
	Result<std::size_t> frameSize = ethernet.Encode(frame.bytes);
	if (frameSize.IsOk()) {
		frame.length = frameSize.Value();
	}

	return frame;
}


// The quoted part of an ICMP error (RFC 792): the first 28 bytes of the datagram that failed. Its IPv4 header runs from quotedSource to
// quotedDestination with the protocol quotedProtocol, and its payload starts with the two ports and the sequence number.
inline std::array<uint8, 28U> IcmpQuote(
	Ipv4Address quotedSource,
	Ipv4Address quotedDestination,
	uint16 quotedSourcePort,
	uint16 quotedDestinationPort,
	uint32 quotedSequence,
	uint8 quotedProtocol)
{
	std::array<uint8, 28U> quote{};
	quote[0] = 0x45U;
	quote[2] = 0x00U;
	quote[3] = 40U;
	quote[8] = 64U;
	quote[9] = quotedProtocol;
	for (std::size_t index = 0U; index < 4U; index++) {
		quote[12U + index] = quotedSource.bytes[index];
		quote[16U + index] = quotedDestination.bytes[index];
	}

	quote[20] = static_cast<uint8>(quotedSourcePort >> 8U);
	quote[21] = static_cast<uint8>(quotedSourcePort & 0xFFU);
	quote[22] = static_cast<uint8>(quotedDestinationPort >> 8U);
	quote[23] = static_cast<uint8>(quotedDestinationPort & 0xFFU);
	quote[24] = static_cast<uint8>(quotedSequence >> 24U);
	quote[25] = static_cast<uint8>(quotedSequence >> 16U);
	quote[26] = static_cast<uint8>(quotedSequence >> 8U);
	quote[27] = static_cast<uint8>(quotedSequence);
	return quote;
}


// An ICMP Destination Unreachable (RFC 792, RFC 1191 section 4 for code 4) from source to destination, with the given quote. The quote may be
// cut short, so a test can send every length of it. The next-hop MTU goes in the two bytes after the unused word, which only code 4 uses. The
// checksum covers the whole message: the eight-byte header and the quote.
inline TestFrame IcmpMessage(
	Ipv4Address source,
	MacAddress sourceMac,
	MacAddress destinationMac,
	Ipv4Address destination,
	uint8 code,
	uint16 nextHopMtu,
	std::span<const uint8> quote)
{
	std::array<uint8, 8U + 28U> message{};
	std::size_t messageLength = 8U + quote.size();
	message[0] = 3U;
	message[1] = code;
	message[6] = static_cast<uint8>(nextHopMtu >> 8U);
	message[7] = static_cast<uint8>(nextHopMtu & 0xFFU);
	for (std::size_t index = 0U; index < quote.size(); index++) {
		message[8U + index] = quote[index];
	}

	TcpIp::InternetChecksum checksum;
	checksum.Add(std::span<const uint8>(message.data(), messageLength));
	uint16 sum = checksum.Finish();
	message[2] = static_cast<uint8>(sum >> 8U);
	message[3] = static_cast<uint8>(sum & 0xFFU);

	TestFrame frame;
	TcpIp::Ipv4Packet datagram;
	datagram.identification = 0x0200U;
	datagram.timeToLive = 64;
	datagram.protocol = TcpIp::Ipv4Packet::protocolIcmp;
	datagram.source = source;
	datagram.destination = destination;
	datagram.payload = std::span<const uint8>(message.data(), messageLength);
	std::array<uint8, EthernetLink::MaxFrameSize> ipBytes{};
	Result<std::size_t> ipSize = datagram.Encode(ipBytes);
	if (ipSize.IsErr()) {
		return frame;
	}

	TcpIp::EthernetFrame ethernet;
	ethernet.destination = destinationMac;
	ethernet.source = sourceMac;
	ethernet.etherType = TcpIp::EthernetFrame::etherTypeIpv4;
	ethernet.payload = std::span<const uint8>(ipBytes.data(), ipSize.Value());
	Result<std::size_t> frameSize = ethernet.Encode(frame.bytes);
	if (frameSize.IsOk()) {
		frame.length = frameSize.Value();
	}

	return frame;
}


// An ICMP Destination Unreachable that quotes a TCP segment of the given ports and sequence number, with the quoted datagram's protocol TCP.
inline TestFrame IcmpUnreachable(
	Ipv4Address source,
	MacAddress sourceMac,
	MacAddress destinationMac,
	Ipv4Address destination,
	uint8 code,
	uint16 nextHopMtu,
	Ipv4Address quotedSource,
	Ipv4Address quotedDestination,
	uint16 quotedSourcePort,
	uint16 quotedDestinationPort,
	uint32 quotedSequence)
{
	std::array<uint8, 28U> quote = IcmpQuote(
		quotedSource,
		quotedDestination,
		quotedSourcePort,
		quotedDestinationPort,
		quotedSequence,
		TcpIp::Ipv4Packet::protocolTcp);
	return IcmpMessage(source, sourceMac, destinationMac, destination, code, nextHopMtu, quote);
}


// Injects a frame into a link as if it came from the wire, and returns whether the link took it.
inline bool Deliver(SimulatedLink& link, const TestFrame& frame) {
	return link.Inject(frame.View()) == ResultStatus::ok;
}


// Opens a connection of host to remote over link, with the handshake that the peer answers: the ARP reply of the peer MAC, then the SYN,ACK
// with the peer's initial sequence number, window and MSS option (0 for none). The SYN that the host sent is found in the sent log. Returns the
// handle, and the connection's own port and initial sequence number through the two out parameters. The test's clock is not moved.
template <typename HostType>
inline TcpIp::TcpSocket OpenScripted(HostType& host, SimulatedLink& link, Endpoint remote, MacAddress peerMac, uint32 peerSequence, uint16 peerWindow, uint16 peerMss, const TcpIp::TcpSocketSettings& settings, uint16& localPort, uint32& localSequence) {
	std::size_t before = link.SentCount();
	Result<TcpIp::TcpSocket> handle = host.ConnectTcp(remote, settings);
	if (handle.IsErr()) {
		return TcpIp::TcpSocket{};
	}

	// The ARP request for the peer is the first frame after the connect; the reply makes the host send the SYN, which is the frame after that.
	std::array<uint8, 60> reply = ArpReplyFrame(peerMac, remote.address, link.GetMacAddress(), host.GetAddress());
	static_cast<void>(link.Inject(reply));
	host.Poll();
	std::size_t syn = before + 1U;
	localPort = SentSourcePort(link, syn);
	localSequence = SentSequence(link, syn);

	TcpIp::TcpSegment synAck = MakeSegment(remote.port, localPort, peerSequence, localSequence + 1U, static_cast<uint8>(tcpSyn | tcpAck), peerWindow);
	synAck.maximumSegmentSize = peerMss;
	TestFrame frame = PeerSegment(peerMac, link.GetMacAddress(), remote.address, host.GetAddress(), synAck, 0x0300U);
	static_cast<void>(Deliver(link, frame));
	host.Poll();
	return handle.Value();
}


// The index of the last TCP frame that the link sent, or the sent count when none is in the log.
inline std::size_t LastSentTcpIndex(const SimulatedLink& link) {
	std::size_t total = link.SentCount();
	std::size_t first = total > SimulatedLink::logDepth ? total - SimulatedLink::logDepth : 0U;
	for (std::size_t index = total; index > first; index--) {
		if (SentIsTcp(link, index - 1U)) {
			return index - 1U;
		}
	}

	return total;
}


// Makes the host know the MAC address of a peer, by the ARP reply that the peer sends, and polls it. Its segments to the peer then leave at once.
template <typename HostType>
inline void LearnPeer(HostType& host, SimulatedLink& link, Endpoint peer, MacAddress peerMac) {
	std::array<uint8, 60> reply = ArpReplyFrame(peerMac, peer.address, link.GetMacAddress(), host.GetAddress());
	static_cast<void>(link.Inject(reply));
	host.Poll();
}


// A segment of the peer to the host's port: the peer's port and address are the source, with the given sequence and acknowledgment numbers,
// flags and window. The frame is built with the codecs, as PeerSegment builds it.
inline TestFrame PeerFrame(Endpoint peer, MacAddress peerMac, MacAddress hostMac, Ipv4Address hostAddress, uint16 hostPort, uint32 sequence, uint32 acknowledgment, uint8 flags, uint16 window) {
	TcpIp::TcpSegment segment = MakeSegment(peer.port, hostPort, sequence, acknowledgment, flags, window);
	return PeerSegment(peerMac, hostMac, peer.address, hostAddress, segment, 0x0400U);
}


}
