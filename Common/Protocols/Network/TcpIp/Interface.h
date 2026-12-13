#pragma once
// The TCP/IP interface of stage 1b-1: one IPv4 address on an EthernetLink, with the ARP cache, the IPv4 receive and send paths, and the
// ICMP echo responder. It is built by InterfaceBuilder (InterfaceBuilder.h), as TcpIp::Interface<+[]{ return TcpIp::InterfaceBuilder()...; }>,
// and it is driven by Poll(). It never blocks, and it has no task of its own.
//
// Receive. Poll() takes every waiting frame in place: PeekFrame(), handle the bytes, ReleaseFrame(). A frame is never copied, except that
// an outgoing packet waiting for its ARP reply is copied into the pending table, where it is kept as a built frame.
// - A frame whose destination MAC is neither ours nor the broadcast address is dropped. Multicast is dropped too, in ReceiveAcceptsDestination:
//   the check is in one function, so the UDP multicast of stage 1b-2 extends it there.
// - EtherType ARP (0x0806) goes to the ARP handler, EtherType IPv4 (0x0800) to the IPv4 handler, and any other EtherType is unsupported.
// - ARP (RFC 826): an ARP packet whose sender pair is in the cache updates that entry, whoever the packet is for. A pair that is not in the
//   cache is added only when the packet is for this interface, the target protocol address being ours. A request for our address is answered
//   with a reply (RFC 826, the ARP packet generation). A packet whose sender address is 0.0.0.0 teaches nothing. A learned pair releases the
//   packets that wait for it.
//   A packet is dropped before any of that, and counted in arpBadSender, when its sender MAC is a group address (the broadcast included), or its
//   sender address is one that no sender may claim (the source classes of RFC 1122 section 3.2.1.3). A sender address that is ours is an
//   address conflict (RFC 5227 section 2.4): it is counted in arpAddressConflicts and neither learned nor answered. The sender MAC is not
//   required to equal the Ethernet source MAC, since proxy ARP and bridges may differ, and RFC 826 does not require it.
// - IPv4 (RFC 791, RFC 1122 section 3.2.1.3): a datagram whose source is a broadcast, 0.0.0.0, multicast, class E or loopback is dropped and
//   counted in framesBadSource, before any protocol sees it. A datagram is then accepted for our address, for the limited broadcast 255.255.255.255,
//   and for the directed broadcast of our subnet. A fragment, a datagram with MF set or a non-zero offset (RFC 791 section 3.2), is dropped and counted.
//   The datagram then goes to the one dispatch point, DispatchIpv4, by its protocol. ICMP is handled; UDP, TCP and every other protocol are
//   counted as unsupported and not answered. Stage 1b-2 adds UDP to DispatchIpv4 and ICMP Port Unreachable beside it.
// - ICMP (RFC 792, RFC 1122 section 3.2.2.6): an Echo Request gets an Echo Reply with the same identifier, sequence number and data, sent from our
//   address to the frame's source MAC, at once. A reply never waits for ARP and never takes a pending slot, and it adds no cache entry (see
//   SendEchoReply). A request from a broadcast or multicast source MAC is not answered. A request to a broadcast address is not answered: RFC 1122 section 3.2.2.6 lets a host ignore it, and answering
//   would let one request draw a reply from every host on the subnet. Other ICMP types, the Echo Reply included, are counted and ignored in this
//   stage; there is no ping client yet to take a reply.
//
// Send. SendIpv4() (protected: the internal entry of the protocol modules) takes a destination, a protocol and a payload.
// - With no address set, a send is refused with notReady.
// - A limited broadcast and the directed broadcast of our subnet go to the broadcast MAC address, with no ARP.
// - A destination on our subnet (destination AND netmask equal to our network) is the next hop. Any other destination goes to the gateway.
//   With no gateway set, the send is refused with networkIsUnreachable.
// - The next hop's MAC comes from the ARP cache. A hit sends the frame at once. A miss queues the built frame in the pending table, with
//   the destination MAC still to be filled in, and sends an ARP request (RFC 826). The request is repeated once a second. After the third
//   request, one second after it, the waiting packets are dropped and counted. A full table refuses the send with busy. A send that queues
//   returns ok: the frame is accepted, and it goes out when its next hop answers.
// - The datagram has TTL 64, the identification is a counter (the first datagram carries 1), and DF is set: this stack does not fragment, so
//   a path that would need fragments drops the datagram and the sender learns of it, rather than the stack splitting it.
// - The frame is padded to 60 bytes by EthernetFrame::Encode (RFC 894).
// - A datagram larger than the link's MTU is refused with messageTooLong, since it would need a fragment.
//
// Address. SetAddress() sets the address, netmask and gateway, and sends one gratuitous ARP announcement (RFC 826: the sender and the target
// protocol address are ours). It refuses an address that is zero or the limited broadcast, a netmask that is not a run of ones, and a gateway
// outside the subnet. The waiting packets are dropped, since they carry the old address. ClearAddress() drops the waiting packets and empties
// the ARP cache. With no address the interface sends nothing, and answers nothing: ARP that is about another address updates a cache entry
// if one is live, and no entry is added, since no packet is for us.
//
// Buffers. One transmit-sized buffer, frameBuffer, holds every outgoing frame, built in place: the upper layer writes its message at
// IpPayloadArea(), the IPv4 header goes in front of it, and the Ethernet header in front of that, with the padding after. ARP packets are
// built there too. Each waiting frame of the pending table is a copy of the finished frame, so the table takes one transmit-sized buffer per
// slot. A message is never built from a buffer that is also its destination, since the codecs copy and the copies do not overlap.
//
// Statistics (InterfaceStatistics) are kept only when the builder has Statistics(). Without it the member is empty and the counting code is
// not built.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/AddressCodec.h>
#include <Protocols/Network/TcpIp/ArpCacheTable.h>
#include <Protocols/Network/TcpIp/ArpPacket.h>
#include <Protocols/Network/TcpIp/EthernetFrame.h>
#include <Protocols/Network/TcpIp/IcmpPacket.h>
#include <Protocols/Network/TcpIp/InterfaceBuilder.h>
#include <Protocols/Network/TcpIp/Ipv4Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


namespace TcpIp {


// The counts of the interface, each of them an event counted once. A frame is counted in framesReceived when it is taken, and then in
// exactly one of the drops, or in the counter of what it did.
struct InterfaceStatistics {
	uint32 framesReceived = 0U;
	uint32 framesNotForUs = 0U;
	uint32 framesMalformed = 0U;
	uint32 framesBadChecksum = 0U;
	uint32 framesFragment = 0U;
	uint32 framesUnsupported = 0U;
	uint32 framesBadSource = 0U;
	uint32 arpRequestsSent = 0U;
	uint32 arpRepliesSent = 0U;
	uint32 arpRequestsReceived = 0U;
	uint32 arpRepliesReceived = 0U;
	uint32 arpBadSender = 0U;
	uint32 arpAddressConflicts = 0U;
	uint32 echoRepliesSent = 0U;
	uint32 icmpIgnored = 0U;
	uint32 pendingPacketsDropped = 0U;
};


// The empty counters of an interface built without Statistics().
struct NoInterfaceStatistics {
};


template <auto build>
class Interface {
public:
	using BuilderType = decltype(build());
	using StatisticsType = std::conditional_t<BuilderType::statisticsEnabled, InterfaceStatistics, NoInterfaceStatistics>;


private:
	// The time between two ARP requests of one resolution, and the number of requests sent before the packets are dropped (RFC 826).
	static constexpr uint32 arpRetryIntervalMs = 1000U;
	static constexpr uint8 arpRequestLimit = 3U;
	static constexpr uint8 defaultTimeToLive = 64U;

	static constexpr MacAddress broadcastMac{ { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF } };
	static constexpr Ipv4Address limitedBroadcast = Ipv4Address(255, 255, 255, 255);
	static constexpr uint8 protocolIcmp = Ipv4Packet::protocolIcmp;

	static constexpr BuilderType builder = build();
	static constexpr bool checked = builder.Check();
	static_assert(checked, "TcpIp: the interface builder was not checked");

	static constexpr InterfaceSettings settings = builder.GetSettings();
	static constexpr std::size_t arpCacheEntries = settings.arpCacheEntries;
	static constexpr std::size_t arpPendingFrames = settings.arpPendingFrames;
	static constexpr std::size_t transmitBufferSize = settings.transmitBufferSize;
	static constexpr bool statisticsBuilt = BuilderType::statisticsEnabled;
	static constexpr uint32 (*clockFunction)() = BuilderType::clockFunction;


	// One outgoing IPv4 packet that waits for the ARP reply of its next hop. The frame is built, and the destination MAC address is written in
	// when the reply comes. The attempts and the due time are the state of the resolution of nextHop: every packet that waits for one address
	// carries the same values, so the timer can look at any one of them.
	struct PendingPacket {
		Ipv4Address nextHop;
		std::array<uint8, transmitBufferSize> frame{};
		std::size_t frameLength = 0U;
		uint32 sequence = 0U;
		uint32 dueMs = 0U;
		uint8 attempts = 0U;
		bool used = false;
	};


	EthernetLink& link;
	bool hasAddress = false;
	Ipv4Address address;
	Ipv4Address netmask;
	Ipv4Address gateway;
	uint16 identification = 0U;
	uint32 pendingSequence = 0U;
	ArpCacheTable<arpCacheEntries> arpCache{};
	std::array<PendingPacket, arpPendingFrames> pending{};
	std::array<uint8, transmitBufferSize> frameBuffer{};
	[[no_unique_address]] StatisticsType statistics{};


public:
	explicit Interface(EthernetLink& given) : link(given) {
	}


	// Takes every waiting frame, then runs the timers of the ARP resolutions. Never blocks.
	void Poll() {
		uint32 now = clockFunction();
		ReceiveFrames(now);
		RunTimers(now);
	}


	// Sets the address, netmask and gateway, and announces the address with one gratuitous ARP. An address that is zero or the limited broadcast,
	// a netmask that is not a run of ones, and a gateway outside the subnet return invalidParameter, and nothing changes. The status of the
	// announcement is returned: the address is set even when the announcement does not go out, for example while the link is down.
	ResultStatus SetAddress(Ipv4Address newAddress, Ipv4Address newNetmask, Ipv4Address newGateway) {
		if (newAddress.IsZero() || newAddress == limitedBroadcast) {
			return ResultStatus::invalidParameter;
		}

		if (!IsContiguousMask(newNetmask)) {
			return ResultStatus::invalidParameter;
		}

		if (!newGateway.IsZero() && !SameNetwork(newGateway, newAddress, newNetmask)) {
			return ResultStatus::invalidParameter;
		}

		DropAllPending();
		hasAddress = true;
		address = newAddress;
		netmask = newNetmask;
		gateway = newGateway;
		return SendGratuitousArp();
	}


	// Removes the address, and with it the ARP cache and the waiting packets. Afterwards the interface sends nothing and answers nothing.
	void ClearAddress() {
		DropAllPending();
		arpCache.Clear();
		hasAddress = false;
		address = Ipv4Address();
		netmask = Ipv4Address();
		gateway = Ipv4Address();
	}


	bool HasAddress() const {
		return hasAddress;
	}


	Ipv4Address GetAddress() const {
		return address;
	}


	Ipv4Address GetNetmask() const {
		return netmask;
	}


	Ipv4Address GetGateway() const {
		return gateway;
	}


	// The counters. Without Statistics() in the builder the value has no members.
	StatisticsType GetStatistics() const {
		return statistics;
	}


protected:
	// The offset of the IPv4 payload in frameBuffer: after the Ethernet header and the IPv4 header, which has no options.
	static constexpr std::size_t ipPayloadOffset = EthernetFrame::headerSize + Ipv4Packet::minimumHeaderSize;

	// The bytes of frameBuffer where an IPv4 payload goes. An upper layer writes its message here, from the start, and sends it with
	// SendIpv4InPlace(). The span is at most transmitBufferSize - ipPayloadOffset bytes long.
	std::span<uint8> IpPayloadArea() {
		return std::span<uint8>(frameBuffer).subspan(ipPayloadOffset);
	}


	// Sends one IPv4 datagram to destination, with protocol and payload, by the routing of the send path. The payload is copied into the frame
	// first, so it may be any span that is not inside frameBuffer. Returns ok when the frame was sent or queued for its ARP reply, or the status
	// that refused it.
	ResultStatus SendIpv4(Ipv4Address destination, uint8 protocol, std::span<const uint8> payload) {
		if (Ipv4Packet::minimumHeaderSize + payload.size() > link.GetMtu()) {
			return ResultStatus::messageTooLong;
		}

		if (ipPayloadOffset + payload.size() > frameBuffer.size()) {
			return ResultStatus::bufferOverflow;
		}

		CopyBytes(frameBuffer.data() + ipPayloadOffset, payload.data(), payload.size());
		return SendIpv4InPlace(destination, protocol, payload.size());
	}


	// Sends the payload that is already in IpPayloadArea(), payloadLength bytes long: the IPv4 header is written in front of it and the Ethernet
	// header in front of that, with the padding after. The routing is that of SendIpv4(). Returns ok when the frame was sent or queued for its
	// ARP reply, or the status that refused it.
	ResultStatus SendIpv4InPlace(Ipv4Address destination, uint8 protocol, std::size_t payloadLength) {
		ResultStatus checked = CheckIpv4Payload(payloadLength);
		if (checked != ResultStatus::ok) {
			return checked;
		}

		std::size_t datagramLength = Ipv4Packet::minimumHeaderSize + payloadLength;
		bool broadcast = IsBroadcastAddress(destination);
		Ipv4Address nextHop = destination;
		if (!broadcast && !SameNetwork(destination, address, netmask)) {
			if (gateway.IsZero()) {
				return ResultStatus::networkIsUnreachable;
			}

			nextHop = gateway;
		}

		ResultStatus header = WriteIpv4Header(destination, protocol, payloadLength);
		if (header != ResultStatus::ok) {
			return header;
		}

		if (broadcast) {
			return TransmitFrame(broadcastMac, datagramLength);
		}

		uint32 now = clockFunction();
		MacAddress nextHopMac;
		if (arpCache.Lookup(nextHop, now, nextHopMac)) {
			return TransmitFrame(nextHopMac, datagramLength);
		}

		return QueuePending(nextHop, datagramLength, now);
	}


	// The send path with a known destination MAC: the frame goes to destinationMac at once, with no routing, no ARP and no pending slot. A reply
	// uses it, to the source MAC of the request. The payload is in IpPayloadArea(), payloadLength bytes long. The routing is not done, so the
	// destination is only written into the header.
	ResultStatus SendIpv4ToMac(const MacAddress& destinationMac, Ipv4Address destination, uint8 protocol, std::size_t payloadLength) {
		ResultStatus checked = CheckIpv4Payload(payloadLength);
		if (checked != ResultStatus::ok) {
			return checked;
		}

		ResultStatus header = WriteIpv4Header(destination, protocol, payloadLength);
		if (header != ResultStatus::ok) {
			return header;
		}

		return TransmitFrame(destinationMac, Ipv4Packet::minimumHeaderSize + payloadLength);
	}


	// The checks of a payload of payloadLength bytes against the state of the interface and the frame buffer: an address is set, the datagram
	// fits the link's MTU, and the payload fits IpPayloadArea().
	ResultStatus CheckIpv4Payload(std::size_t payloadLength) const {
		if (!hasAddress) {
			return ResultStatus::notReady;
		}

		if (Ipv4Packet::minimumHeaderSize + payloadLength > link.GetMtu()) {
			return ResultStatus::messageTooLong;
		}

		if (ipPayloadOffset + payloadLength > frameBuffer.size()) {
			return ResultStatus::bufferOverflow;
		}

		return ResultStatus::ok;
	}


	// Writes the IPv4 header of the datagram in front of the payload in IpPayloadArea(), with the fields of the send path. Nothing is sent.
	ResultStatus WriteIpv4Header(Ipv4Address destination, uint8 protocol, std::size_t payloadLength) {
		Ipv4Packet datagram;
		datagram.identification = NextIdentification();
		datagram.dontFragment = true;
		datagram.timeToLive = defaultTimeToLive;
		datagram.protocol = protocol;
		datagram.source = address;
		datagram.destination = destination;
		Result<std::size_t> header = datagram.EncodeHeader(std::span<uint8>(frameBuffer).subspan(EthernetFrame::headerSize), payloadLength);
		if (header.IsErr()) {
			return header.Error();
		}

		return ResultStatus::ok;
	}


private:
	// Takes the frames that wait, one by one, and releases each one after it is handled.
	void ReceiveFrames(uint32 now) {
		for (;;) {
			std::span<const uint8> frame = link.PeekFrame();
			if (frame.empty()) {
				return;
			}

			HandleFrame(frame, now);
			if (link.ReleaseFrame(frame) != ResultStatus::ok) {
				return;
			}
		}
	}


	void HandleFrame(std::span<const uint8> frame, uint32 now) {
		CountStatistic(&InterfaceStatistics::framesReceived);
		Result<EthernetFrame> decoded = EthernetFrame::Decode(frame);
		if (decoded.IsErr()) {
			CountDecodeError(decoded.Error());
			return;
		}

		const EthernetFrame& ethernet = decoded.Value();
		if (!ReceiveAcceptsDestination(ethernet.destination)) {
			CountStatistic(&InterfaceStatistics::framesNotForUs);
			return;
		}

		if (ethernet.etherType == EthernetFrame::etherTypeArp) {
			HandleArp(ethernet.payload, now);
		} else if (ethernet.etherType == EthernetFrame::etherTypeIpv4) {
			HandleIpv4(ethernet.payload, ethernet.source);
		} else {
			CountStatistic(&InterfaceStatistics::framesUnsupported);
		}
	}


	// The one place that decides which destination MAC addresses are taken: ours and the broadcast address. Multicast is refused for now.
	// UDP multicast in stage 1b-2 takes its groups here.
	bool ReceiveAcceptsDestination(const MacAddress& destination) const {
		if (destination == broadcastMac) {
			return true;
		}

		if (IsMulticast(destination)) {
			return false;
		}

		return destination == link.GetMacAddress();
	}


	void HandleArp(std::span<const uint8> payload, uint32 now) {
		Result<ArpPacket> decoded = ArpPacket::Decode(payload);
		if (decoded.IsErr()) {
			CountDecodeError(decoded.Error());
			return;
		}

		const ArpPacket& arp = decoded.Value();
		bool isRequest = arp.operation == ArpPacket::operationRequest;
		if (isRequest) {
			CountStatistic(&InterfaceStatistics::arpRequestsReceived);
		} else {
			CountStatistic(&InterfaceStatistics::arpRepliesReceived);
		}

		// A sender MAC that is a group address, the broadcast address included, is no station (RFC 826 names a unicast sender).
		if (IsMulticast(arp.senderMacAddress)) {
			CountStatistic(&InterfaceStatistics::arpBadSender);
			return;
		}

		// A sender address of 0.0.0.0 is an ARP probe (RFC 5227 section 2.1.1): it teaches nothing. Answering probes for our address is
		// the RFC 5227 module of a later stage.
		if (arp.senderAddress.IsZero()) {
			return;
		}

		// Another host that claims our address is an address conflict (RFC 5227 section 2.4). It is neither learned nor answered here:
		// the conflict defence is the RFC 5227 module of a later stage.
		if (hasAddress && arp.senderAddress == address) {
			CountStatistic(&InterfaceStatistics::arpAddressConflicts);
			return;
		}

		// The source classes of RFC 1122 section 3.2.1.3 that no sender may claim, as for a datagram's source.
		if (IsBadSourceAddress(arp.senderAddress)) {
			CountStatistic(&InterfaceStatistics::arpBadSender);
			return;
		}

		bool targetIsUs = hasAddress && arp.targetAddress == address;
		bool learned = arpCache.Merge(arp.senderAddress, arp.senderMacAddress, now);
		if (!learned && targetIsUs) {
			arpCache.Insert(arp.senderAddress, arp.senderMacAddress, now);
			learned = true;
		}

		if (isRequest && targetIsUs) {
			static_cast<void>(SendArpPacket(ArpPacket::operationReply, arp.senderMacAddress, arp.senderMacAddress, arp.senderAddress));
		}

		if (learned) {
			FlushPending(arp.senderAddress, arp.senderMacAddress);
		}
	}


	// The IPv4 receive path. The frame's source MAC is kept with the datagram, because a reply goes to it (see SendEchoReply).
	void HandleIpv4(std::span<const uint8> payload, const MacAddress& sourceMac) {
		Result<Ipv4Packet> decoded = Ipv4Packet::Decode(payload);
		if (decoded.IsErr()) {
			CountDecodeError(decoded.Error());
			return;
		}

		const Ipv4Packet& datagram = decoded.Value();
		if (IsBadSourceAddress(datagram.source)) {
			CountStatistic(&InterfaceStatistics::framesBadSource);
			return;
		}

		if (!ReceiveAcceptsDestinationAddress(datagram.destination)) {
			CountStatistic(&InterfaceStatistics::framesNotForUs);
			return;
		}

		if (datagram.IsFragment()) {
			CountStatistic(&InterfaceStatistics::framesFragment);
			return;
		}

		DispatchIpv4(datagram, sourceMac);
	}


	// True for a source address that no received datagram may carry (RFC 1122 section 3.2.1.3): the limited broadcast and the directed
	// broadcast of our subnet, 0.0.0.0, multicast (224.0.0.0/4), class E (240.0.0.0/4) and loopback (127.0.0.0/8). A datagram that carries one
	// is dropped before any protocol sees it, so a spoofed broadcast source cannot draw a reply from the whole subnet.
	// 0.0.0.0 is refused for now. RFC 1122 permits it only for a host that is learning its own address, which is the DHCP client of stage 1c;
	// that client will accept it here for its own exchange, and no other datagram.
	bool IsBadSourceAddress(Ipv4Address source) const {
		if (source.IsZero() || IsBroadcastAddress(source)) {
			return true;
		}

		uint8 firstOctet = static_cast<uint8>(ToWord(source) >> 24U);
		return firstOctet == 127U || (firstOctet & 0xF0U) == 0xE0U || (firstOctet & 0xF0U) == 0xF0U;
	}


	bool ReceiveAcceptsDestinationAddress(Ipv4Address destination) const {
		return hasAddress && (destination == address || IsBroadcastAddress(destination));
	}


	// The one dispatch point of the IPv4 protocols. Stage 1b-2 adds UDP here.
	void DispatchIpv4(const Ipv4Packet& datagram, const MacAddress& sourceMac) {
		if (datagram.protocol == protocolIcmp) {
			HandleIcmp(datagram, sourceMac);
		} else {
			CountStatistic(&InterfaceStatistics::framesUnsupported);
		}
	}


	void HandleIcmp(const Ipv4Packet& datagram, const MacAddress& sourceMac) {
		Result<IcmpPacket> decoded = IcmpPacket::Decode(datagram.payload);
		if (decoded.IsErr()) {
			CountDecodeError(decoded.Error());
			return;
		}

		const IcmpPacket& message = decoded.Value();
		if (message.type != IcmpPacket::typeEchoRequest || IsBroadcastAddress(datagram.destination)) {
			CountStatistic(&InterfaceStatistics::icmpIgnored);
			return;
		}

		// The reply goes to the MAC address the request came from, and that must be a unicast address: a frame from a broadcast or a multicast
		// source has no one to answer.
		if (sourceMac == broadcastMac || IsMulticast(sourceMac)) {
			CountStatistic(&InterfaceStatistics::icmpIgnored);
			return;
		}

		SendEchoReply(datagram.source, sourceMac, message);
	}


	// The reply of RFC 1122 section 3.2.2.6: the same identifier, sequence number and data, from our address. The request's data is copied from
	// the received frame into the IPv4 payload area of frameBuffer, after the echo header, and the header is written in front of it.
	//
	// The reply is sent to the source MAC of the request's frame, at once, with no ARP and no pending slot. Many embedded stacks answer this way.
	// RFC 826 covers the ARP cache, not the IP packets that teach it, so the reply does not add a cache entry either: the cache is still
	// filled only by ARP packets. A flood of echo requests from hosts that are not in the cache therefore cannot fill the pending table
	// that the application's own sends wait in.
	void SendEchoReply(Ipv4Address destination, const MacAddress& destinationMac, const IcmpPacket& request) {
		std::span<uint8> area = IpPayloadArea();
		std::size_t dataOffset = IcmpPacket::echoHeaderSize;
		if (dataOffset + request.data.size() > area.size()) {
			return;
		}

		CopyBytes(area.data() + dataOffset, request.data.data(), request.data.size());

		IcmpPacket reply;
		reply.type = IcmpPacket::typeEchoReply;
		reply.code = 0U;
		reply.identifier = request.identifier;
		reply.sequenceNumber = request.sequenceNumber;

		Result<std::size_t> size = reply.EncodeHeader(area, request.data.size());
		if (size.IsErr()) {
			return;
		}

		if (SendIpv4ToMac(destinationMac, destination, protocolIcmp, size.Value()) == ResultStatus::ok) {
			CountStatistic(&InterfaceStatistics::echoRepliesSent);
		}
	}


	// Writes the Ethernet header in front of the IPv4 datagram that is in frameBuffer, for destinationMac, and returns the frame's length.
	Result<std::size_t> FrameDatagram(const MacAddress& destinationMac, std::size_t datagramLength) {
		EthernetFrame frame;
		frame.destination = destinationMac;
		frame.source = link.GetMacAddress();
		frame.etherType = EthernetFrame::etherTypeIpv4;
		return frame.EncodeHeader(frameBuffer, datagramLength);
	}


	// Frames the datagram in frameBuffer for destinationMac, and sends it.
	ResultStatus TransmitFrame(const MacAddress& destinationMac, std::size_t datagramLength) {
		Result<std::size_t> framed = FrameDatagram(destinationMac, datagramLength);
		if (framed.IsErr()) {
			return framed.Error();
		}

		return link.SendFrame(std::span<const uint8>(frameBuffer.data(), framed.Value()));
	}


	// Builds the frame of the datagram in a pending slot, with the destination MAC still to be written, and starts the resolution of nextHop
	// unless a packet already waits for it.
	ResultStatus QueuePending(Ipv4Address nextHop, std::size_t datagramLength, uint32 now) {
		PendingPacket* slot = FindFreePending();
		if (slot == nullptr) {
			return ResultStatus::busy;
		}

		// The frame is built with a zero destination, which FlushPending fills in when the reply comes. It is copied into the slot before the ARP
		// request below is built in the same buffer.
		Result<std::size_t> framed = FrameDatagram(MacAddress(), datagramLength);
		if (framed.IsErr()) {
			return framed.Error();
		}

		CopyBytes(slot->frame.data(), frameBuffer.data(), framed.Value());
		PendingPacket* sharing = FindPendingFor(nextHop);
		slot->nextHop = nextHop;
		slot->frameLength = framed.Value();
		pendingSequence = pendingSequence + 1U;
		slot->sequence = pendingSequence;
		slot->used = true;
		if (sharing != nullptr) {
			slot->attempts = sharing->attempts;
			slot->dueMs = sharing->dueMs;
		} else {
			slot->attempts = 1U;
			slot->dueMs = now + arpRetryIntervalMs;
			static_cast<void>(SendArpPacket(ArpPacket::operationRequest, broadcastMac, MacAddress(), nextHop));
		}

		return ResultStatus::ok;
	}


	// Sends the waiting packets of nextHop, in the order they were queued, now that its MAC address is known.
	void FlushPending(Ipv4Address nextHop, const MacAddress& nextHopMac) {
		for (;;) {
			PendingPacket* first = nullptr;
			for (PendingPacket& slot : pending) {
				if (slot.used && slot.nextHop == nextHop && (first == nullptr || slot.sequence < first->sequence)) {
					first = &slot;
				}
			}

			if (first == nullptr) {
				return;
			}

			AddressCodec::PutMacAddress(first->frame, 0, nextHopMac);
			ResultStatus status = link.SendFrame(std::span<const uint8>(first->frame.data(), first->frameLength));
			first->used = false;
			if (status != ResultStatus::ok) {
				CountStatistic(&InterfaceStatistics::pendingPacketsDropped);
			}
		}
	}


	// The ARP resolutions of the waiting packets. A resolution whose time has come sends its next request, or, when the third has gone out
	// and a second has passed, drops the packets that wait for it.
	void RunTimers(uint32 now) {
		for (PendingPacket& slot : pending) {
			if (!slot.used || !Ticks::Reached(now, slot.dueMs)) {
				continue;
			}

			if (slot.attempts >= arpRequestLimit) {
				DropPendingFor(slot.nextHop);
				continue;
			}

			Ipv4Address nextHop = slot.nextHop;
			static_cast<void>(SendArpPacket(ArpPacket::operationRequest, broadcastMac, MacAddress(), nextHop));
			for (PendingPacket& other : pending) {
				if (other.used && other.nextHop == nextHop) {
					other.attempts = static_cast<uint8>(other.attempts + 1U);
					other.dueMs = now + arpRetryIntervalMs;
				}
			}
		}
	}


	void DropPendingFor(Ipv4Address nextHop) {
		for (PendingPacket& slot : pending) {
			if (slot.used && slot.nextHop == nextHop) {
				slot.used = false;
				CountStatistic(&InterfaceStatistics::pendingPacketsDropped);
			}
		}
	}


	void DropAllPending() {
		for (PendingPacket& slot : pending) {
			if (slot.used) {
				slot.used = false;
				CountStatistic(&InterfaceStatistics::pendingPacketsDropped);
			}
		}
	}


	PendingPacket* FindFreePending() {
		for (PendingPacket& slot : pending) {
			if (!slot.used) {
				return &slot;
			}
		}

		return nullptr;
	}


	PendingPacket* FindPendingFor(Ipv4Address nextHop) {
		for (PendingPacket& slot : pending) {
			if (slot.used && slot.nextHop == nextHop) {
				return &slot;
			}
		}

		return nullptr;
	}


	// Builds an ARP packet for our address and sends it in an Ethernet frame to destinationMac. The sender is us; the target is targetMac and
	// targetAddress. A request goes to the broadcast address with a zero target MAC, and a reply goes to the requester.
	ResultStatus SendArpPacket(uint16 operation, const MacAddress& destinationMac, const MacAddress& targetMac, Ipv4Address targetAddress) {
		ArpPacket packet;
		packet.operation = operation;
		packet.senderMacAddress = link.GetMacAddress();
		packet.senderAddress = address;
		packet.targetMacAddress = targetMac;
		packet.targetAddress = targetAddress;

		Result<std::size_t> packetSize = packet.Encode(std::span<uint8>(frameBuffer).subspan(EthernetFrame::headerSize));
		if (packetSize.IsErr()) {
			return packetSize.Error();
		}

		EthernetFrame frame;
		frame.destination = destinationMac;
		frame.source = link.GetMacAddress();
		frame.etherType = EthernetFrame::etherTypeArp;

		Result<std::size_t> framed = frame.EncodeHeader(frameBuffer, packetSize.Value());
		if (framed.IsErr()) {
			return framed.Error();
		}

		ResultStatus status = link.SendFrame(std::span<const uint8>(frameBuffer.data(), framed.Value()));
		if (status == ResultStatus::ok) {
			if (operation == ArpPacket::operationRequest) {
				CountStatistic(&InterfaceStatistics::arpRequestsSent);
			} else {
				CountStatistic(&InterfaceStatistics::arpRepliesSent);
			}
		}

		return status;
	}


	ResultStatus SendGratuitousArp() {
		return SendArpPacket(ArpPacket::operationRequest, broadcastMac, MacAddress(), address);
	}


	bool IsBroadcastAddress(Ipv4Address destination) const {
		return destination == limitedBroadcast || IsDirectedBroadcast(destination);
	}


	// True for the directed broadcast of our subnet: our network, and all ones in the host part.
	bool IsDirectedBroadcast(Ipv4Address destination) const {
		if (!hasAddress || !SameNetwork(destination, address, netmask)) {
			return false;
		}

		uint32 hostBits = ~ToWord(netmask);
		return (ToWord(destination) & hostBits) == hostBits;
	}


	static bool SameNetwork(Ipv4Address first, Ipv4Address second, Ipv4Address mask) {
		return (ToWord(first) & ToWord(mask)) == (ToWord(second) & ToWord(mask));
	}


	// True when the mask is a run of ones followed by zeros, such as 255.255.255.0 or 0.0.0.0.
	static bool IsContiguousMask(Ipv4Address mask) {
		uint32 inverted = ~ToWord(mask);
		return (inverted & (inverted + 1U)) == 0U;
	}


	static bool IsMulticast(const MacAddress& mac) {
		return (mac.bytes[0] & 0x01U) != 0U;
	}


	static uint32 ToWord(Ipv4Address address) {
		return (static_cast<uint32>(address.bytes[0]) << 24U) | (static_cast<uint32>(address.bytes[1]) << 16U) |
			(static_cast<uint32>(address.bytes[2]) << 8U) | static_cast<uint32>(address.bytes[3]);
	}


	uint16 NextIdentification() {
		identification = static_cast<uint16>(identification + 1U);
		return identification;
	}


	void CountDecodeError(ResultStatus status) {
		if (status == ResultStatus::checksumMismatch) {
			CountStatistic(&InterfaceStatistics::framesBadChecksum);
		} else if (status == ResultStatus::notSupported) {
			CountStatistic(&InterfaceStatistics::framesUnsupported);
		} else {
			CountStatistic(&InterfaceStatistics::framesMalformed);
		}
	}


	// Adds one to a counter, when the builder has Statistics(). Without it the call compiles to nothing.
	void CountStatistic(uint32 InterfaceStatistics::* counter) {
		if constexpr (statisticsBuilt) {
			statistics.*counter = statistics.*counter + 1U;
		} else {
			static_cast<void>(counter);
		}
	}
};


}
