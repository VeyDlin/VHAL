#pragma once
// The TCP/IP interface: one IPv4 address on an EthernetLink, with the ARP cache, the IPv4 receive and send paths, the UDP sockets (Udp()), the
// TCP connections (Tcp()), and the ICMP echo responder. It is built by InterfaceBuilder (InterfaceBuilder.h), as TcpIp::Interface<+[]{ return TcpIp::InterfaceBuilder()...; }>,
// and it is driven by Poll(). It never blocks, and it has no task of its own.
//
// Receive. Poll() takes every waiting frame in place: PeekFrame(), handle the bytes, ReleaseFrame(). A frame is never copied, except that
// an outgoing packet waiting for its ARP reply is copied into the pending table, where it is kept as a built frame.
// - A frame whose destination MAC is neither ours nor the broadcast address is dropped, in ReceiveAcceptsDestination. A multicast MAC address is
//   taken for an IPv4 frame only, and only with MulticastGroups(); HandleMulticastIpv4 then checks the mapped MAC address of the group (RFC 1112
//   section 6.4) and that the group is joined.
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
//   counted in framesBadSource, before any protocol sees it. The one exception is the DHCP server's datagram from 0.0.0.0, with DhcpServer()
//   (IsServerClientDatagram). A datagram is then accepted for our address, for the limited broadcast 255.255.255.255,
//   and for the directed broadcast of our subnet. A fragment, a datagram with MF set or a non-zero offset (RFC 791 section 3.2), is dropped and counted.
//   The datagram then goes to the one dispatch point, DispatchIpv4, by its protocol. ICMP is handled; UDP and TCP are handled with Udp() and
//   Tcp(), and every other protocol is counted as unsupported and not answered. With Udp() a UDP datagram goes to the socket on its port, or is
//   answered with ICMP Port Unreachable when no socket holds the port (HandleUdp and SendPortUnreachable, RFC 1122 section 4.1.3.1).
// - ICMP (RFC 792, RFC 1122 section 3.2.2.6): an Echo Request gets an Echo Reply with the same identifier, sequence number and data, sent from our
//   address to the frame's source MAC, at once. A reply never waits for ARP and never takes a pending slot, and it adds no cache entry (see
//   SendEchoReply). A request from a broadcast or multicast source MAC is not answered. A request to a broadcast address is not answered: RFC 1122 section 3.2.2.6 lets a host ignore it, and answering
//   would let one request draw a reply from every host on the subnet. With Tcp(), a Destination Unreachable that quotes a segment of one of our
//   connections acts on that connection (HandleTcpIcmp). Other ICMP types, the Echo Reply included, are counted and ignored; there is no ping
//   client yet to take a reply.
//
// The link's service handler is passed on by SetServiceHandler(), and HasFrame() says whether a frame waits on the link without taking it.
//
// Send. SendIpv4() (protected: the internal entry of the protocol modules) takes a destination, a protocol and a payload.
// - With no address set, a send is refused with notReady. With Dhcp(), a socket the DHCP client marked sends from 0.0.0.0 to the limited
//   broadcast, and only that (RFC 2131 section 4.1).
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
// if one is live, and no entry is added, since no packet is for us. An address change (SetAddress() to another address) and ClearAddress() fail
// every open TCP connection with networkDroppedConnection, and send nothing for them; the same address again changes nothing.
//
// TCP (Tcp() only; RFC 9293). The connections are a table of slots (TcpConnectionTable), each with its TcpConnection and its two rings. The
// calls ConnectTcp, SendTcp, ReceiveTcp, ShutdownTcp, CloseTcp, AbortTcp and StatusOf take a TcpSocket handle; a stale handle is refused with
// notExist. Each call that changes a connection runs its timers and sends its output at once, and Poll() does the same for every busy slot
// after the ARP timers.
// - A segment is checked and decoded (TcpSegment::Decode); a bad checksum is counted in segmentsDroppedBadChecksum. It goes to the connection
//   of its remote end and local port (FindConnection). A segment for no connection draws a reset, to the source MAC of its frame, with no ARP,
//   unless it is itself a reset (TcpSegment::ResetFor). A segment to a broadcast or multicast address, or from a multicast source, gets no answer.
// - A connection's segment goes through SendIpv4InPlace. A segment whose next hop has no ARP entry, while a packet already waits for that
//   hop, is not queued behind it: the connection's output ends there, and the segment is asked for again on the next call. A refused
//   segment is not Sent, so it is asked for again too, except an RST, which closes its connection even when the link refuses it.
// - The sizes: the segment announces the smaller of the link's MTU less 40 and the receive ring, and sends segments of at most
//   the smallest of the MTU less 40, the transmit buffer less 54 and half the send ring, so that two full segments fit into the ring (see
//   TcpSegmentSizes). A link, buffer or ring too small for 64-byte segments makes ConnectTcp refuse with messageTooLong.
// - An ICMP Destination Unreachable that quotes one of our segments acts on its connection (HandleTcpIcmp): the sequence number must be in
//   flight, codes 0, 1 and 5 are soft errors (networkIsUnreachable), codes 2 and 3 refuse the opening (connectionRefused) and are soft errors
//   otherwise, and code 4 lowers the segment size to the next-hop MTU less 40 (RFC 1191). A next-hop MTU below 68, and every other code, is ignored.
// - Without Tcp() a TCP segment is counted in framesUnsupported, and the interface has none of the TCP storage (the table is empty).
// - Memory (TcpBuffersFromAllocator() only). The rings of the connections and of the listeners' connections come from the IPinnedAllocator that
//   SetTcpAllocator() gives. A claim takes two blocks, and the blocks of a free slot go back after each frame of Poll() and in each call that can
//   free a slot (ReturnFreeTcpBlocks). A claim gives back the blocks that its free slot still holds before it takes new ones.
// - Listeners (TcpListeners() only). ListenTcp takes a port with no address needed. A SYN for no connection to the port of a listener, and to our
//   own address, opens a passive connection (OpenFromSyn): the slot belongs to the listener, with no handle, until AcceptTcp hands it out. The
//   backlog of the listener bounds its connections that nobody accepted, half open or established. A SYN with no room, or from a peer that
//   ConnectTcp could not reach, is dropped in silence, so that the peer tries again. A RST in SYN-RECEIVED ends the connection without an
//   error. CloseTcpListener resets the connections that nobody accepted; the accepted ones are not touched.
// - TIME-WAIT table (TcpTimeWait(), 4 entries with Tcp()). A connection whose handle the application let go moves there once its last output is
//   out: from TIME-WAIT, or from FIN-WAIT-2 when released, so its slot is free at once. A segment for an entry is answered from the table
//   (HandleTimeWait) with the rules of RFC 9293 section 3.10.7.4 for TIME-WAIT. Its answers go to the source MAC of the frame, with no ARP and no
//   pending place, and count in segmentsSent. An entry expires at a poll, and a lookup after its time refuses it.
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
#include <Protocols/Network/TcpIp/TcpConnection.h>
#include <Protocols/Network/TcpIp/TcpConnectionTable.h>
#include <Protocols/Network/TcpIp/TcpListenerTable.h>
#include <Protocols/Network/TcpIp/TcpSegment.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Protocols/Network/TcpIp/UdpPacket.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Protocols/Network/TcpIp/UdpSocketTable.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/IPinnedAllocator.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>
#include <span>
#include <type_traits>


namespace TcpIp {


// The DHCP client (DhcpClient.h). It is a friend of the interface, for the hooks that Dhcp() builds (LinkMacAddress and MarkUnaddressed).
template <typename ClientInterface>
class DhcpClient;


// The DHCP server (DhcpServer.h). It is a friend of the interface, for the hooks that DhcpServer() builds (MarkDhcpServer and SendToMac).
template <typename ServerInterface, std::size_t Leases>
class DhcpServer;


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

	// True when the builder has Udp(), and when it has MulticastGroups() too. The UDP members exist only then (see the UDP functions below).
	static constexpr bool udpEnabled = build().GetSettings().udpSockets > 0U;
	static constexpr bool multicastEnabled = build().GetSettings().multicastGroups > 0U;
	static constexpr bool statisticsEnabled = BuilderType::statisticsEnabled;
	static constexpr bool dhcpEnabled = build().GetSettings().dhcpEnabled;
	static constexpr bool dhcpServerEnabled = build().GetSettings().dhcpServerEnabled;

	// True when the builder has Tcp(). The TCP functions below exist only then, and an interface without it holds no TCP storage.
	static constexpr bool tcpEnabled = build().GetSettings().tcpConnections > 0U;


private:
	template <typename ClientInterface>
	friend class DhcpClient;

	template <typename ServerInterface, std::size_t Leases>
	friend class DhcpServer;

	// The test's view of the TCP slots (.test/TcpMemoryTestAccess.h). It reads the table and changes nothing.
	friend struct TcpMemoryTestAccess;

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
	static constexpr bool udpStatisticsBuilt = udpEnabled && statisticsBuilt;
	static constexpr std::size_t udpSocketCount = settings.udpSockets;
	static constexpr std::size_t udpReceiveBytes = settings.udpReceiveBytes;
	static constexpr std::size_t multicastGroupCount = settings.multicastGroups;
	static constexpr uint32 icmpErrorIntervalMs = settings.icmpErrorIntervalMs;
	static constexpr uint32 (*clockFunction)() = BuilderType::clockFunction;
	using UdpTableType = std::conditional_t<udpEnabled, UdpSocketTable<udpSocketCount, udpReceiveBytes, multicastGroupCount, dhcpEnabled, dhcpServerEnabled>, NoUdpSocketTable>;
	using UdpStatisticsType = std::conditional_t<udpStatisticsBuilt, UdpStatistics, NoUdpStatistics>;
	static constexpr std::size_t tcpConnectionCount = settings.tcpConnections;
	static constexpr std::size_t tcpSendBytes = settings.tcpSendBytes;
	static constexpr std::size_t tcpReceiveBytes = settings.tcpReceiveBytes;
	static constexpr bool tcpStatisticsBuilt = tcpEnabled && statisticsBuilt;
	static constexpr uint32 tcpMinimumRetransmitMs = settings.tcpMinimumRetransmitMs;
	static constexpr uint32 tcpMaximumSegmentLifetimeMs = settings.tcpMaximumSegmentLifetimeMs;
	static constexpr uint32 tcpGiveUpMs = settings.tcpGiveUpMs;
	static constexpr std::size_t tcpOutOfOrderRanges = settings.tcpOutOfOrderRanges;
	static constexpr std::size_t tcpListenerCount = settings.tcpListeners;
	static constexpr bool tcpListenersEnabled = tcpListenerCount > 0U;
	static constexpr std::size_t tcpTimeWaitEntries = settings.tcpTimeWaitEntries;
	static constexpr bool tcpTimeWaitEnabled = tcpEnabled && tcpTimeWaitEntries > 0U;
	static constexpr bool tcpBuffersFromAllocator = settings.tcpBuffersFromAllocator;

	// The longest sleep of a thread while output waits for a link that is down: the service handler wakes it when the link comes up, and this bounds
	// the wait when a handler is not set.
	static constexpr uint32 tcpLinkDownWakeMs = 100U;


	// The time of a TIME-WAIT entry, 2 MSL. The builder keeps the MSL at most MaximumTcpIntervalMs / 2, so this fits in 32 bits.
	static constexpr uint32 tcpTimeWaitLifetimeMs = 2U * tcpMaximumSegmentLifetimeMs;

	// The header bytes of a TCP segment in an IPv4 datagram without options, and with the Ethernet header in front of them.
	static constexpr uint32 tcpHeaderBytes = static_cast<uint32>(Ipv4Packet::minimumHeaderSize + TcpSegment::minimumHeaderSize);
	static constexpr uint32 tcpFrameHeaderBytes = static_cast<uint32>(EthernetFrame::headerSize) + tcpHeaderBytes;

	// The smallest path MTU at which every host takes a segment of 536 bytes with its headers (RFC 9293 section 3.7.1): 576.
	static constexpr uint32 tcpMinimumMtu = 536U + tcpHeaderBytes;

	// The smallest datagram that every IPv4 host takes (RFC 791 section 3.2): a next-hop MTU below it is not a router's value.
	static constexpr uint16 ipv4MinimumMtu = 68U;

	// The bytes after the quoted IPv4 header that an ICMP error carries: the first 8 bytes of the quoted transport header (RFC 792).
	static constexpr std::size_t icmpQuotedTransportBytes = 8U;

	// The segments beyond the send ring's size that one call of SendSlotOutput may take: the control segments, RST, FIN, ACK and SYN. The bound
	// makes the call end, even when the link refuses a segment in a way that makes no progress.
	static constexpr std::size_t controlSegmentAllowance = 16U;
	using TcpTableType = std::conditional_t<tcpEnabled, TcpConnectionTable<tcpConnectionCount, tcpSendBytes, tcpReceiveBytes, BuilderType::randomFunction, tcpOutOfOrderRanges, tcpListenersEnabled, tcpTimeWaitEntries, tcpBuffersFromAllocator>, NoTcpConnectionTable>;
	using TcpListenerTableType = std::conditional_t<tcpListenersEnabled, TcpListenerTable<tcpListenerCount>, NoTcpListenerTable>;
	using TcpStatisticsType = std::conditional_t<tcpStatisticsBuilt, TcpStatistics, NoTcpStatistics>;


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
	[[no_unique_address]] UdpTableType udp{};
	[[no_unique_address]] UdpStatisticsType udpStatistics{};
	[[no_unique_address]] TcpTableType tcp{};
	[[no_unique_address]] TcpListenerTableType listeners{};
	[[no_unique_address]] TcpStatisticsType tcpStatistics{};


public:
	explicit Interface(EthernetLink& given) : link(given) {
	}


	// Takes every waiting frame, then runs the timers of the ARP resolutions, then, with Tcp(), the timers and the output of each connection. Never
	// blocks. With Tcp() the clock is read again after the frames: a connection stores the time of each arrival it takes, and the timers after
	// them must not be given an earlier time, or a stored time that lies after it would make an elapsed time wrap.
	void Poll() {
		uint32 now = clockFunction();
		ReceiveFrames(now);
		if constexpr (tcpEnabled) {
			now = clockFunction();
		}

		RunTimers(now);
		if constexpr (tcpEnabled) {
			RunTcpOutput(now);
			ReturnFreeTcpBlocks();
		}
	}


	// Installs the link's service handler (EthernetLink::SetServiceHandler) and returns the link's status. The interface itself never calls it:
	// the thread that calls Poll() is woken by it, and Poll() takes the frames.
	ResultStatus SetServiceHandler(EthernetLink::ServiceDelegate handler) {
		return link.SetServiceHandler(handler);
	}


	// True when a frame waits on the link. It takes nothing: the link gives the same view until the frame is released, so Poll() takes it.
	bool HasFrame() {
		return !link.PeekFrame().empty();
	}


	// The milliseconds from now to the stack's next deadline, for a thread that sleeps between two passes of Poll(): the least of the ARP retries and
	// the waiting packets (their due times), and, with Tcp(), the deadline of each busy connection (TcpConnection::MillisecondsToDeadline). A segment
	// that a link that is up refused in the last pass is still due, and it is due in 1 ms, not now, so that a busy link does not make the thread
	// spin. A segment that waits for an ARP reply counts with its pending packet, and not with the connection. Output that waits for a link that is
	// down is not due by a clock: the link's service handler wakes the thread when the link comes up. Nothing is due at any time when the result is
	// Ticks::NoDeadline. The expiry of an ARP cache entry and of a TIME-WAIT entry is not a deadline: each is checked when it is looked up.
	// Call it after a pass or a call of the application, so that everything due now has been done.
	uint32 MillisecondsToDeadline() const {
		uint32 now = clockFunction();
		uint32 next = Ticks::NoDeadline;
		for (const PendingPacket& slot : pending) {
			if (slot.used) {
				next = Ticks::Sooner(next, Ticks::UntilReached(now, slot.dueMs));
			}
		}

		if constexpr (tcpEnabled) {
			for (std::size_t index = 0U; index < tcpConnectionCount; ++index) {
				if (!tcp.IsFree(index)) {
					next = Ticks::Sooner(next, TcpDeadlineOf(index, now));
				}
			}
		}

		return next;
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

		// Another address ends every TCP connection, since their segments carry the old one. They send nothing: the peer's connections end by
		// their own timers. The same address changes nothing.
		if (hasAddress && !(newAddress == address)) {
			if constexpr (tcpEnabled) {
				FailTcpConnections(ResultStatus::networkDroppedConnection);
			}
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
		if constexpr (tcpEnabled) {
			FailTcpConnections(ResultStatus::networkDroppedConnection);
		}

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


	// The clock of the interface, in milliseconds. A caller that waits on the sockets reads its timeouts with it.
	uint32 Now() const {
		return clockFunction();
	}


	// The counters of the UDP module. The function exists only with both Udp() and Statistics().
	UdpStatisticsType GetUdpStatistics() const requires (udpEnabled && statisticsBuilt) {
		return udpStatistics;
	}


	// Opens a UDP socket on localPort. Port 0 picks a free ephemeral port (RFC 6335 section 6). A port that an open socket holds is refused with
	// addressAlreadyInUse. busy means that every socket is open, or that no ephemeral port is free. allowBroadcast lets SendTo reach a broadcast
	// address, as SO_BROADCAST does on other stacks: the flag is the caller's choice, and it is off by default.
	Result<UdpSocket> OpenUdp(uint16 localPort, bool allowBroadcast = false) requires (udpEnabled) {
		uint16 port = localPort;
		if (port == 0U) {
			bool found = false;
			port = udp.ChooseEphemeralPort(found);
			if (!found) {
				return ResultStatus::busy;
			}
		} else if (udp.PortInUse(port)) {
			return ResultStatus::addressAlreadyInUse;
		}

		UdpSocket handle = udp.Open(port, allowBroadcast);
		if (!handle.IsValid()) {
			return ResultStatus::busy;
		}

		return handle;
	}


	// The local port of an open socket: the one OpenUdp chose for port 0. notExist for a stale handle.
	Result<uint16> LocalPortOf(UdpSocket socket) const requires (udpEnabled) {
		const typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		return open->localPort;
	}


	// Sends one datagram from the socket's port to to. The data is copied into IpPayloadArea() after the UDP header, the checksum is computed over
	// the pseudo-header (RFC 768), and the datagram goes out by SendIpv4InPlace, so it waits for ARP like any other. data must not lie inside the
	// interface's own frame buffer. A datagram that the frame cannot carry is refused with messageTooLong: this stack does not fragment. A broadcast
	// destination needs a socket opened with allowBroadcast, and is refused with permissionDenied otherwise. notExist for a stale handle.
	ResultStatus SendTo(UdpSocket socket, Endpoint to, std::span<const uint8> data) requires (udpEnabled) {
		const typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		if (!open->allowBroadcast && IsBroadcastAddress(to.address)) {
			return ResultStatus::permissionDenied;
		}

		if constexpr (dhcpEnabled) {
			// With no address, a socket that the DHCP client marked sends from 0.0.0.0 to the limited broadcast, and nothing else does.
			if (!hasAddress && open->dhcp.unaddressed && to.address == limitedBroadcast) {
				return SendUnaddressedBroadcast(open->localPort, to, data);
			}
		}

		ResultStatus checked = CheckIpv4Payload(UdpPacket::headerSize + data.size());
		if (checked != ResultStatus::ok) {
			return checked;
		}

		std::span<uint8> area = IpPayloadArea();
		if (!data.empty()) {
			CopyBytes(area.data() + UdpPacket::headerSize, data.data(), data.size());
		}

		UdpPacket packet;
		packet.sourcePort = open->localPort;
		packet.destinationPort = to.port;
		Result<std::size_t> written = packet.EncodeHeader(address, to.address, area, data.size());
		if (written.IsErr()) {
			return written.Error();
		}

		// A group's frame goes to the group's mapped MAC address, at once: a group is not routed, and it is not resolved by ARP (RFC 1112 section 6.4).
		if (IsMulticastAddress(to.address)) {
			return SendIpv4ToMac(UdpTableType::MulticastMacOf(to.address), to.address, Ipv4Packet::protocolUdp, written.Value());
		}

		return SendIpv4InPlace(to.address, Ipv4Packet::protocolUdp, written.Value());
	}


	// Takes the oldest datagram of the socket's queue, copies it into buffer and removes it. A datagram longer than the buffer is truncated, and
	// truncated is set. It does not wait: timeout when the queue is empty. notExist for a stale handle.
	Result<UdpDatagram> ReceiveFrom(UdpSocket socket, std::span<uint8> buffer) requires (udpEnabled) {
		typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		Endpoint from;
		std::span<const uint8> data;
		ResultStatus status = open->queue.Front(from, data);
		if (status == ResultStatus::empty) {
			return ResultStatus::timeout;
		}

		if (status != ResultStatus::ok) {
			return status;
		}

		UdpDatagram result;
		result.truncated = data.size() > buffer.size();
		std::size_t copied = result.truncated ? buffer.size() : data.size();
		if (copied > 0U) {
			CopyBytes(buffer.data(), data.data(), copied);
		}

		result.size = static_cast<uint32>(copied);
		result.from = from;
		open->queue.Pop();
		return result;
	}


	// Closes the socket: its queue is emptied and its memberships are dropped. notExist for a stale handle.
	ResultStatus CloseUdp(UdpSocket socket) requires (udpEnabled) {
		if (!udp.Close(socket)) {
			return ResultStatus::notExist;
		}

		return ResultStatus::ok;
	}


	// Joins a multicast group for the socket (RFC 1112 section 5). The group must be a class D address, and the socket receives its datagrams
	// on its port. busy when the MulticastGroups() table is full, and notExist for a stale handle. No IGMP report is sent in this stage.
	ResultStatus JoinMulticast(UdpSocket socket, Ipv4Address group) requires (udpEnabled && multicastEnabled) {
		const typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		if (!IsMulticastAddress(group)) {
			return ResultStatus::invalidParameter;
		}

		return udp.Join(socket.index, group);
	}


	// Leaves a multicast group that the socket joined. notFound when it had not joined, and notExist for a stale handle.
	ResultStatus LeaveMulticast(UdpSocket socket, Ipv4Address group) requires (udpEnabled && multicastEnabled) {
		const typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		return udp.Leave(socket.index, group);
	}


	// Sets the allocator that gives the rings of the TCP connections and of the listeners: a connection takes two pinned blocks from it when it is
	// claimed, and gives them back when its slot is free (TcpBuffersFromAllocator). It is set before the first connection, and the interface keeps
	// the reference: the allocator must outlive the interface. A second call is refused with busy while a slot holds a block of the first one. When
	// no block is held, the new allocator takes over, and the first one is not asked for anything more. The interface's destructor gives back the
	// blocks it still holds. ok otherwise.
	ResultStatus SetTcpAllocator(Memory::IPinnedAllocator& allocator) requires (tcpBuffersFromAllocator) {
		if (tcp.HoldsMemory()) {
			return ResultStatus::busy;
		}

		tcp.SetAllocator(allocator);
		return ResultStatus::ok;
	}


	// Opens a TCP connection to to (RFC 9293 section 3.10.1, the active OPEN). The socket settings give the connect timeout and the local port; a port of 0
	// lets the interface choose one (RFC 6056). The connection's SYN goes out at once, or waits for the ARP reply of the next hop (RFC 826). The
	// refusals are checked in this order: invalidParameter for a port of 0, a connect timeout of 0 or above MaximumTcpIntervalMs, a keep-alive above
	// it, or a destination that is broadcast, multicast, zero, loopback or class E (RFC 1122 section 3.2.1.3); a ring size that is not 0 without
	// TcpBuffersFromAllocator gives notSupported, and one outside 536 to 65535 gives invalidParameter; notReady without an address, or without an
	// allocator when TcpBuffersFromAllocator is built; invalidParameter for our own address; networkIsUnreachable for a destination off the subnet when
	// there is no gateway; addressAlreadyInUse for a given port that a connection holds with the same remote end; busy when every connection is open;
	// outOfMemory when the allocator gives no block for the rings, and then no slot is taken and nothing is sent. A stale handle is refused by every
	// call on it with notExist.
	Result<TcpSocket> ConnectTcp(Endpoint to, const TcpSocketSettings& socketSettings = {}) requires (tcpEnabled) {
		if (socketSettings.connectTimeoutMs == 0U || socketSettings.connectTimeoutMs > MaximumTcpIntervalMs || socketSettings.keepAliveMs > MaximumTcpIntervalMs ||
			to.port == 0U || IsBadSourceAddress(to.address)) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus sized = CheckTcpBufferBytes(socketSettings.sendBytes, socketSettings.receiveBytes);
		if (sized != ResultStatus::ok) {
			return sized;
		}

		if (!hasAddress) {
			return ResultStatus::notReady;
		}

		if constexpr (tcpBuffersFromAllocator) {
			if (!tcp.HasAllocator()) {
				return ResultStatus::notReady;
			}
		}

		if (to.address == address) {
			return ResultStatus::invalidParameter;
		}

		if (!SameNetwork(to.address, address, netmask) && gateway.IsZero()) {
			return ResultStatus::networkIsUnreachable;
		}

		if constexpr (tcpTimeWaitEnabled) {
			ExpireTimeWait(clockFunction());
		}

		if (socketSettings.localPort != 0U && tcp.PortInUse(socketSettings.localPort, to)) {
			return ResultStatus::addressAlreadyInUse;
		}

		if (!HasFreeTcpSlot()) {
			return ResultStatus::busy;
		}

		uint32 now = clockFunction();
		uint16 port = socketSettings.localPort;
		if (port == 0U) {
			port = tcp.ChooseLocalPort(address, to);
		}

		// The rings of this connection: the socket's sizes, or the builder's where the socket gives 0. The segments are sized from them.
		uint32 sendBytes = socketSettings.sendBytes == 0U ? static_cast<uint32>(tcpSendBytes) : socketSettings.sendBytes;
		uint32 receiveBytes = socketSettings.receiveBytes == 0U ? static_cast<uint32>(tcpReceiveBytes) : socketSettings.receiveBytes;
		uint32 announced = 0U;
		uint32 sending = 0U;
		if (TcpSegmentSizes(announced, sending, sendBytes, receiveBytes) != ResultStatus::ok) {
			return ResultStatus::messageTooLong;
		}

		uint32 initialSequence = tcp.ChooseInitialSequence(address, port, to, now);
		Result<TcpSocket> claimed = tcp.Claim(port, to, sendBytes, receiveBytes);
		if (claimed.IsErr()) {
			return claimed.Error();
		}

		TcpSocket handle = claimed.Value();
		typename TcpTableType::Slot* slot = tcp.Resolve(handle);
		slot->connection.OpenActive(Endpoint{ address, port }, to, initialSequence, static_cast<uint16>(announced), socketSettings, TcpLimitsFor(sending), now);
		CountTcpStatistic(&TcpStatistics::connectionsOpened);
		RunSlotOutput(handle.index, now);
		return handle;
	}


	// Queues data in the send ring of the connection, and sends what the window allows at once. Returns the number of bytes the ring accepted, busy
	// when it is full, and the stored error or connectionClosed (TcpConnection::Send).
	Result<uint32> SendTcp(TcpSocket socket, std::span<const uint8> data) requires (tcpEnabled) {
		typename TcpTableType::Slot* slot = tcp.Resolve(socket);
		if (slot == nullptr) {
			return ResultStatus::notExist;
		}

		Result<uint32> accepted = slot->connection.Send(data);
		RunSlotOutput(socket.index, clockFunction());
		return accepted;
	}


	// Takes the bytes of the receive ring into buffer. An ACK goes out at once when the window grew enough (RFC 9293 section 3.8.6.2.2). timeout when
	// nothing has come yet, connectionClosed after the peer's FIN, and the stored error after a failure (TcpConnection::Receive).
	Result<uint32> ReceiveTcp(TcpSocket socket, std::span<uint8> buffer) requires (tcpEnabled) {
		typename TcpTableType::Slot* slot = tcp.Resolve(socket);
		if (slot == nullptr) {
			return ResultStatus::notExist;
		}

		Result<uint32> received = slot->connection.Receive(buffer);
		RunSlotOutput(socket.index, clockFunction());
		return received;
	}


	// Ends the send side: the FIN follows the queued data and goes out at once (RFC 9293 section 3.10.4). ok when the close is in place.
	ResultStatus ShutdownTcp(TcpSocket socket) requires (tcpEnabled) {
		typename TcpTableType::Slot* slot = tcp.Resolve(socket);
		if (slot == nullptr) {
			return ResultStatus::notExist;
		}

		ResultStatus status = slot->connection.ShutdownSend();
		RunSlotOutput(socket.index, clockFunction());
		return status;
	}


	// The application lets the handle go (RFC 9293 section 3.10.4, CLOSE). The FIN goes out at once, or the RST when unread bytes are lost. The handle
	// is stale from now on. The slot is free at once when the TIME-WAIT table takes the connection over, and otherwise when the connection has closed,
	// which for TIME-WAIT is after 2 MSL. ok, or notExist for a stale handle.
	ResultStatus CloseTcp(TcpSocket socket) requires (tcpEnabled) {
		typename TcpTableType::Slot* slot = tcp.Resolve(socket);
		if (slot == nullptr) {
			return ResultStatus::notExist;
		}

		uint32 now = clockFunction();
		slot->connection.Release(now);
		RunSlotOutput(socket.index, now);
		tcp.Release(socket);
		if constexpr (tcpTimeWaitEnabled) {
			SettleTimeWait(socket.index, now);
		}

		ReturnFreeTcpBlocks();
		return ResultStatus::ok;
	}


	// Aborts the connection (RFC 9293 section 3.10.5): one RST goes to the peer at once when the state has a connection to tear down, and the slot is
	// free at once. The RST is best effort: when the link refuses it, it is lost. ok, or notExist for a stale handle.
	ResultStatus AbortTcp(TcpSocket socket) requires (tcpEnabled) {
		typename TcpTableType::Slot* slot = tcp.Resolve(socket);
		if (slot == nullptr) {
			return ResultStatus::notExist;
		}

		Endpoint peer = slot->remote;
		TcpSegment reset;
		if (slot->connection.Abort(reset)) {
			static_cast<void>(SendReset(reset, peer.address, nullptr));
		}

		tcp.Release(socket);
		ReturnFreeTcpBlocks();
		return ResultStatus::ok;
	}


	// The state of the connection, as the caller reads it (TcpStatus). notExist for a stale handle.
	Result<TcpStatus> StatusOf(TcpSocket socket) const requires (tcpEnabled) {
		const typename TcpTableType::Slot* slot = tcp.Resolve(socket);
		if (slot == nullptr) {
			return ResultStatus::notExist;
		}

		return slot->connection.Status();
	}


	// Opens a listener on port (RFC 9293 section 3.10.1, the passive OPEN). Port 0 takes a free ephemeral port. The settings are checked first: invalidParameter
	// for a backlog of 0, a handshake time-out of 0 or above MaximumTcpIntervalMs, and a keep-alive above it. Then addressAlreadyInUse when a listener
	// holds the port, and busy when every listener is open. A listener needs no address, and it stays through an address change. The ring sizes of the
	// settings are refused as in ConnectTcp (notSupported without TcpBuffersFromAllocator, invalidParameter out of range), and without an allocator
	// with TcpBuffersFromAllocator the listener is notReady.
	Result<TcpListener> ListenTcp(uint16 port, const TcpListenerSettings& listenerSettings = {}) requires (tcpListenersEnabled) {
		if (listenerSettings.backlog == 0U || listenerSettings.handshakeTimeoutMs == 0U || listenerSettings.handshakeTimeoutMs > MaximumTcpIntervalMs ||
			listenerSettings.keepAliveMs > MaximumTcpIntervalMs) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus sized = CheckTcpBufferBytes(listenerSettings.sendBytes, listenerSettings.receiveBytes);
		if (sized != ResultStatus::ok) {
			return sized;
		}

		if constexpr (tcpBuffersFromAllocator) {
			if (!tcp.HasAllocator()) {
				return ResultStatus::notReady;
			}
		}

		uint16 localPort = port;
		if constexpr (tcpTimeWaitEnabled) {
			ExpireTimeWait(clockFunction());
		}

		if (localPort == 0U) {
			localPort = tcp.ChooseListenerPort([this](uint16 candidate) -> bool {
				return listeners.PortInUse(candidate);
			});
		} else if (listeners.PortInUse(localPort)) {
			return ResultStatus::addressAlreadyInUse;
		}

		std::size_t index = listeners.FindFree();
		if (index == TcpListenerTableType::noListener) {
			return ResultStatus::busy;
		}

		return listeners.Open(index, localPort, listenerSettings);
	}


	// Hands the application the oldest established connection of the listener that nobody has accepted yet, in the order in which they were
	// established. timeout when none is established yet, and notExist for a stale handle. A connection that failed before it was accepted is not
	// given out: its slot is free.
	Result<TcpSocket> AcceptTcp(TcpListener listener) requires (tcpListenersEnabled) {
		if (listeners.Resolve(listener) == nullptr) {
			return ResultStatus::notExist;
		}

		std::size_t index = tcp.FindAccepted(listener.index, listener.generation);
		if (index == TcpTableType::noConnection) {
			return ResultStatus::timeout;
		}

		CountTcpStatistic(&TcpStatistics::connectionsAccepted);
		return tcp.Accept(index);
	}


	// Closes the listener and frees its port. Each connection that nobody has accepted is aborted: a RST goes to its peer at once, and its slot is
	// free. The accepted connections are not touched. notExist for a stale handle.
	ResultStatus CloseTcpListener(TcpListener listener) requires (tcpListenersEnabled) {
		if (listeners.Resolve(listener) == nullptr) {
			return ResultStatus::notExist;
		}

		for (std::size_t attempt = 0U; attempt < tcpConnectionCount; attempt++) {
			std::size_t index = tcp.FindWaiting(listener.index, listener.generation);
			if (index == TcpTableType::noConnection) {
				break;
			}

			typename TcpTableType::Slot& slot = tcp.slots[index];
			ResultStatus before = TcpErrorOf(index);
			Endpoint peer = slot.remote;
			MacAddress peerMac;
			bool halfOpen = tcp.HalfOpenPeerMac(index, peerMac);
			TcpSegment reset;
			if (slot.connection.Abort(reset)) {
				static_cast<void>(SendReset(reset, peer.address, halfOpen ? &peerMac : nullptr));
			}

			CountTcpFailure(before, index);
		}

		static_cast<void>(listeners.Close(listener));
		ReturnFreeTcpBlocks();
		return ResultStatus::ok;
	}


	// The local port of an open listener. notExist for a stale handle.
	Result<uint16> LocalPortOf(TcpListener listener) const requires (tcpListenersEnabled) {
		const typename TcpListenerTableType::Entry* open = listeners.Resolve(listener);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		return open->localPort;
	}


	// The counters of the TCP module. The function exists only with both Tcp() and Statistics().
	TcpStatistics GetTcpStatistics() const requires (tcpStatisticsBuilt) {
		return tcpStatistics;
	}


protected:
	// The offset of the IPv4 payload in frameBuffer: after the Ethernet header and the IPv4 header, which has no options.
	static constexpr std::size_t ipPayloadOffset = EthernetFrame::headerSize + Ipv4Packet::minimumHeaderSize;

	// The bytes of frameBuffer where an IPv4 payload goes. An upper layer writes its message here, from the start, and sends it with
	// SendIpv4InPlace(). The span is at most transmitBufferSize - ipPayloadOffset bytes long.
	std::span<uint8> IpPayloadArea() {
		return std::span<uint8>(frameBuffer).subspan(ipPayloadOffset);
	}


	// The DHCP client's hooks, built with Dhcp() and used by the client only (a friend): the link's MAC address, which a reply carries as its
	// client hardware address, and the marking of a UDP socket that may send and receive with no address (SendTo and HandleUdp).
	MacAddress LinkMacAddress() const requires (dhcpEnabled) {
		return link.GetMacAddress();
	}


	ResultStatus MarkUnaddressed(UdpSocket socket) requires (udpEnabled && dhcpEnabled) {
		typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		open->dhcp.unaddressed = true;
		return ResultStatus::ok;
	}


private:
	// The DHCP server's hooks, built with DhcpServer() and used by the server only (a friend, declared above). MarkDhcpServer lets the socket take a
	// datagram from 0.0.0.0 to the limited broadcast on its port (IsServerClientDatagram). SendToMac sends one datagram from the socket's port to the
	// MAC address that the server gives, at once, with no ARP and no pending slot, and it adds no cache entry (SendIpv4ToMac). Its source is the
	// interface's address, which the server sends from (RFC 2131 section 4.1).
	ResultStatus MarkDhcpServer(UdpSocket socket) requires (udpEnabled && dhcpServerEnabled) {
		typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		open->dhcpServer.server = true;
		return ResultStatus::ok;
	}


	ResultStatus SendToMac(UdpSocket socket, const MacAddress& destinationMac, Endpoint to, std::span<const uint8> data) requires (udpEnabled && dhcpServerEnabled) {
		const typename UdpTableType::Socket* open = udp.Resolve(socket);
		if (open == nullptr) {
			return ResultStatus::notExist;
		}

		ResultStatus checked = CheckIpv4Payload(UdpPacket::headerSize + data.size());
		if (checked != ResultStatus::ok) {
			return checked;
		}

		std::span<uint8> area = IpPayloadArea();
		if (!data.empty()) {
			CopyBytes(area.data() + UdpPacket::headerSize, data.data(), data.size());
		}

		UdpPacket packet;
		packet.sourcePort = open->localPort;
		packet.destinationPort = to.port;
		Result<std::size_t> written = packet.EncodeHeader(address, to.address, area, data.size());
		if (written.IsErr()) {
			return written.Error();
		}

		return SendIpv4ToMac(destinationMac, to.address, Ipv4Packet::protocolUdp, written.Value());
	}


protected:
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


	// The DHCP client's one send with no address, built with Dhcp(): a datagram from 0.0.0.0 to the limited broadcast, to the broadcast MAC
	// address, with no ARP. The source is the one RFC 1122 section 3.2.1.3 (a) allows during initialization, and DHCPDISCOVER and DHCPREQUEST
	// use it (RFC 2131 section 4.1). SendTo calls it only for a socket that the client marked, and only when no address is set. The checks are
	// those of SendTo's ordinary path, without the address check.
	ResultStatus SendUnaddressedBroadcast(uint16 localPort, Endpoint to, std::span<const uint8> data) requires (dhcpEnabled) {
		std::size_t datagramLength = UdpPacket::headerSize + data.size();
		if (Ipv4Packet::minimumHeaderSize + datagramLength > link.GetMtu()) {
			return ResultStatus::messageTooLong;
		}

		if (ipPayloadOffset + datagramLength > frameBuffer.size()) {
			return ResultStatus::bufferOverflow;
		}

		std::span<uint8> area = IpPayloadArea();
		if (!data.empty()) {
			CopyBytes(area.data() + UdpPacket::headerSize, data.data(), data.size());
		}

		UdpPacket packet;
		packet.sourcePort = localPort;
		packet.destinationPort = to.port;
		Result<std::size_t> written = packet.EncodeHeader(Ipv4Address(), limitedBroadcast, area, data.size());
		if (written.IsErr()) {
			return written.Error();
		}

		ResultStatus header = WriteUnaddressedIpv4Header(limitedBroadcast, Ipv4Packet::protocolUdp, written.Value());
		if (header != ResultStatus::ok) {
			return header;
		}

		return TransmitFrame(broadcastMac, Ipv4Packet::minimumHeaderSize + written.Value());
	}


	// The IPv4 header of the unaddressed datagram: the fields of WriteIpv4Header, with 0.0.0.0 as the source. Built with Dhcp() only.
	ResultStatus WriteUnaddressedIpv4Header(Ipv4Address destination, uint8 protocol, std::size_t payloadLength) requires (dhcpEnabled) {
		Ipv4Packet datagram;
		datagram.identification = NextIdentification();
		datagram.dontFragment = true;
		datagram.timeToLive = defaultTimeToLive;
		datagram.protocol = protocol;
		datagram.source = Ipv4Address();
		datagram.destination = destination;
		Result<std::size_t> header = datagram.EncodeHeader(std::span<uint8>(frameBuffer).subspan(EthernetFrame::headerSize), payloadLength);
		if (header.IsErr()) {
			return header.Error();
		}

		return ResultStatus::ok;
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
			// A frame may free a slot that the next frame of this batch claims, so the blocks go back after each frame (ReturnFreeTcpBlocks).
			if constexpr (tcpEnabled) {
				ReturnFreeTcpBlocks();
			}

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
		if (!ReceiveAcceptsDestination(ethernet.destination, ethernet.etherType)) {
			CountStatistic(&InterfaceStatistics::framesNotForUs);
			return;
		}

		if (ethernet.etherType == EthernetFrame::etherTypeArp) {
			HandleArp(ethernet.payload, now);
		} else if (ethernet.etherType == EthernetFrame::etherTypeIpv4) {
			HandleIpv4(ethernet.payload, ethernet.source, ethernet.destination);
		} else {
			CountStatistic(&InterfaceStatistics::framesUnsupported);
		}
	}


	// The one place that decides which destination MAC addresses are taken: ours and the broadcast address. A multicast MAC address is taken
	// for an IPv4 frame only, and only with MulticastGroups(): HandleMulticastIpv4 then checks that it is the mapped address of the datagram's
	// group, and that the group is joined. Every other multicast frame is refused here, as before.
	bool ReceiveAcceptsDestination(const MacAddress& destination, uint16 etherType) const {
		if (destination == broadcastMac) {
			return true;
		}

		if (IsMulticast(destination)) {
			if constexpr (multicastEnabled) {
				return etherType == EthernetFrame::etherTypeIpv4;
			} else {
				return false;
			}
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
	// The destination MAC address is the frame's, kept with the datagram, because a multicast datagram must match its group's MAC address
	// (HandleMulticastIpv4), and a Port Unreachable must not go to a broadcast or multicast frame.
	void HandleIpv4(std::span<const uint8> payload, const MacAddress& sourceMac, const MacAddress& destinationMac) {
		Result<Ipv4Packet> decoded = Ipv4Packet::Decode(payload);
		if (decoded.IsErr()) {
			CountDecodeError(decoded.Error());
			return;
		}

		const Ipv4Packet& datagram = decoded.Value();
		if (IsBadSourceAddress(datagram.source) && !IsServerClientDatagram(datagram)) {
			CountStatistic(&InterfaceStatistics::framesBadSource);
			return;
		}

		// Without MulticastGroups() a multicast destination is not ours, and it takes the path below, as in stage 1b-1.
		if constexpr (multicastEnabled) {
			if (IsMulticastAddress(datagram.destination)) {
				HandleMulticastIpv4(datagram, payload, sourceMac, destinationMac);
				return;
			}
		}

		if (!ReceiveAcceptsDestinationAddress(datagram.destination)) {
			CountStatistic(&InterfaceStatistics::framesNotForUs);
			return;
		}

		if (datagram.IsFragment()) {
			CountStatistic(&InterfaceStatistics::framesFragment);
			return;
		}

		DispatchIpv4(datagram, payload, sourceMac, destinationMac);
	}


	// A multicast datagram (RFC 1112 section 6.4): taken for UDP only, when its frame's destination MAC address is the mapped address of its
	// group, and the group is joined by a socket on the datagram's port (HandleUdp). The mapping is checked first: a frame to another group's
	// address is not for us. A group that no socket on the port has joined is counted in multicastNotJoined.
	void HandleMulticastIpv4(const Ipv4Packet& datagram, std::span<const uint8> ipDatagram, const MacAddress& sourceMac, const MacAddress& destinationMac) {
		if constexpr (multicastEnabled) {
			if (!hasAddress || datagram.protocol != Ipv4Packet::protocolUdp || destinationMac != UdpTableType::MulticastMacOf(datagram.destination)) {
				CountStatistic(&InterfaceStatistics::framesNotForUs);
				return;
			}

			if (datagram.IsFragment()) {
				CountStatistic(&InterfaceStatistics::framesFragment);
				return;
			}

			HandleUdp(datagram, ipDatagram, sourceMac, destinationMac);
		}
	}


	// True for a source address that no received datagram may carry (RFC 1122 section 3.2.1.3): the limited broadcast and the directed
	// broadcast of our subnet, 0.0.0.0, multicast (224.0.0.0/4), class E (240.0.0.0/4) and loopback (127.0.0.0/8). A datagram that carries one
	// is dropped before any protocol sees it, so a spoofed broadcast source cannot draw a reply from the whole subnet.
	// 0.0.0.0 is refused on receive, except for the one datagram of IsServerClientDatagram. RFC 1122 permits it only as a source during
	// initialization (section 3.2.1.3 (a)), and a DHCP server sends from its own address (RFC 2131 section 4.1).
	bool IsBadSourceAddress(Ipv4Address source) const {
		if (source.IsZero() || IsBroadcastAddress(source)) {
			return true;
		}

		uint8 firstOctet = static_cast<uint8>(ToWord(source) >> 24U);
		return firstOctet == 127U || (firstOctet & 0xF0U) == 0xE0U || (firstOctet & 0xF0U) == 0xF0U;
	}


	// True for a datagram from 0.0.0.0 to the limited broadcast, carried by UDP to the port of the socket that the DHCP server marked. A client
	// that has no address sends its DHCPDISCOVER and DHCPREQUEST this way (RFC 2131 section 4.1), with the source 0.0.0.0, which RFC 1122 section
	// 3.2.1.3 (a) allows during initialization. The port is read from the UDP header, before the UDP module sees the datagram, so a datagram that
	// the marked socket does not take is counted in framesBadSource, as every other one. Built with DhcpServer() only.
	bool IsServerClientDatagram(const Ipv4Packet& datagram) const {
		if constexpr (udpEnabled && dhcpServerEnabled) {
			if (!datagram.source.IsZero() || datagram.destination != limitedBroadcast || datagram.protocol != Ipv4Packet::protocolUdp) {
				return false;
			}

			// A fragment has no UDP header to read the port from, so it is refused here and counted as a bad source.
			if (datagram.IsFragment()) {
				return false;
			}

			if (datagram.payload.size() < UdpPacket::headerSize) {
				return false;
			}

			// The destination port is the UDP header's bytes 2 and 3 (RFC 768), in network order.
			uint16 port = static_cast<uint16>((static_cast<uint16>(datagram.payload[2]) << 8U) | static_cast<uint16>(datagram.payload[3]));
			std::size_t receiver = udp.FindReceiver(port, false, limitedBroadcast);
			return receiver != UdpTableType::noSocket && udp.sockets[receiver].dhcpServer.server;
		} else {
			static_cast<void>(datagram);
			return false;
		}
	}


	bool ReceiveAcceptsDestinationAddress(Ipv4Address destination) const {
		if constexpr (dhcpEnabled) {
			// With no address the interface takes the limited broadcast, which only the DHCP client's socket receives (HandleUdp).
			if (!hasAddress) {
				return destination == limitedBroadcast;
			}
		}

		return hasAddress && (destination == address || IsBroadcastAddress(destination));
	}


	// The one dispatch point of the IPv4 protocols: ICMP, and UDP when the builder has Udp(). Any other protocol, and UDP without Udp(), is
	// counted as unsupported and not answered.
	void DispatchIpv4(const Ipv4Packet& datagram, std::span<const uint8> ipDatagram, const MacAddress& sourceMac, const MacAddress& destinationMac) {
		if (datagram.protocol == protocolIcmp) {
			HandleIcmp(datagram, sourceMac);
			return;
		}

		if constexpr (udpEnabled) {
			if (datagram.protocol == Ipv4Packet::protocolUdp) {
				HandleUdp(datagram, ipDatagram, sourceMac, destinationMac);
				return;
			}
		}

		if constexpr (tcpEnabled) {
			if (datagram.protocol == Ipv4Packet::protocolTcp) {
				HandleTcp(datagram, sourceMac, destinationMac);
				return;
			}
		}

		CountStatistic(&InterfaceStatistics::framesUnsupported);
	}


	// A UDP datagram (RFC 768). It is checked (a checksum that does not verify is dropped and counted, a zero checksum is accepted), and then it is
	// given to the socket bound to its destination port. A broadcast datagram goes to the socket on its port, whatever the socket's broadcast flag
	// (there is none on receive). A multicast datagram goes to a socket on its port that joined the group. A datagram for a port with no socket
	// is answered with Port Unreachable (SendPortUnreachable), unless it was sent to a broadcast or multicast address.
	void HandleUdp(const Ipv4Packet& datagram, std::span<const uint8> ipDatagram, const MacAddress& sourceMac, const MacAddress& destinationMac) {
		if constexpr (udpEnabled) {
			CountUdpStatistic(&UdpStatistics::datagramsReceived);
			Result<UdpPacket> decoded = UdpPacket::Decode(datagram.source, datagram.destination, datagram.payload);
			if (decoded.IsErr()) {
				if (decoded.Error() == ResultStatus::checksumMismatch) {
					CountUdpStatistic(&UdpStatistics::datagramsBadChecksum);
				} else {
					CountDecodeError(decoded.Error());
				}

				return;
			}

			const UdpPacket& packet = decoded.Value();
			bool multicast = IsMulticastAddress(datagram.destination);
			std::size_t receiver = udp.FindReceiver(packet.destinationPort, multicast, datagram.destination);
			if (receiver == UdpTableType::noSocket) {
				if (multicast) {
					CountUdpStatistic(&UdpStatistics::multicastNotJoined);
				} else if (!IsBroadcastAddress(datagram.destination) && destinationMac != broadcastMac) {
					SendPortUnreachable(datagram, ipDatagram, sourceMac, destinationMac);
				}

				return;
			}

			if constexpr (dhcpEnabled) {
				// With no address, only the DHCP client's socket takes a datagram (the limited broadcast, see ReceiveAcceptsDestinationAddress).
				if (!hasAddress && !udp.sockets[receiver].dhcp.unaddressed) {
					CountStatistic(&InterfaceStatistics::framesNotForUs);
					return;
				}
			}

			Endpoint from;
			from.address = datagram.source;
			from.port = packet.sourcePort;
			if (udp.sockets[receiver].queue.Push(from, packet.data) != ResultStatus::ok) {
				CountUdpStatistic(&UdpStatistics::datagramsDroppedQueueFull);
			}
		}
	}


	// The ICMP Port Unreachable of RFC 792 and RFC 1122 section 4.1.3.1: code 3, with the IP header of the datagram and the first 8 bytes of its
	// data. It is sent with SendIpv4ToMac, to the source MAC of the datagram's frame, at once: it never waits for ARP and takes no pending slot,
	// as the echo replies do. RFC 1122 section 3.2.2 forbids an answer to a broadcast or multicast destination, or from a frame whose source is not
	// a unicast address, and lets the errors be rate-limited: at most one per icmpErrorIntervalMs (IcmpErrorInterval()). A suppressed error is
	// counted in portUnreachableSuppressed.
	void SendPortUnreachable(const Ipv4Packet& datagram, std::span<const uint8> ipDatagram, const MacAddress& sourceMac, const MacAddress& destinationMac) {
		if constexpr (udpEnabled) {
			if (destinationMac == broadcastMac || IsMulticast(destinationMac) || IsBroadcastAddress(datagram.destination) ||
				IsMulticastAddress(datagram.destination)) {
				return;
			}

			if (IsBadSourceAddress(datagram.source) || IsMulticast(sourceMac)) {
				return;
			}

			uint32 now = clockFunction();
			if (udp.hasLastPortUnreachable && !Ticks::Elapsed(now, udp.lastPortUnreachableMs, icmpErrorIntervalMs)) {
				CountUdpStatistic(&UdpStatistics::portUnreachableSuppressed);
				return;
			}

			// The quoted part: the IP header, with its options, and the first 8 bytes of the UDP datagram. It is contiguous in the received frame.
			std::size_t headerLength = Ipv4Packet::minimumHeaderSize + datagram.options.size();
			std::size_t quotedData = datagram.payload.size() < UdpPacket::headerSize ? datagram.payload.size() : UdpPacket::headerSize;
			IcmpPacket message;
			message.type = IcmpPacket::typeDestinationUnreachable;
			message.code = IcmpPacket::codePortUnreachable;
			message.data = ipDatagram.first(headerLength + quotedData);
			Result<std::size_t> size = message.Encode(IpPayloadArea());
			if (size.IsErr()) {
				return;
			}

			if (SendIpv4ToMac(sourceMac, datagram.source, protocolIcmp, size.Value()) != ResultStatus::ok) {
				return;
			}

			udp.hasLastPortUnreachable = true;
			udp.lastPortUnreachableMs = now;
			CountUdpStatistic(&UdpStatistics::portUnreachableSent);
		}
	}


	void HandleIcmp(const Ipv4Packet& datagram, const MacAddress& sourceMac) {
		Result<IcmpPacket> decoded = IcmpPacket::Decode(datagram.payload);
		if (decoded.IsErr()) {
			CountDecodeError(decoded.Error());
			return;
		}

		const IcmpPacket& message = decoded.Value();
		if constexpr (tcpEnabled) {
			if (message.type == IcmpPacket::typeDestinationUnreachable) {
				if (!HandleTcpIcmp(datagram, message)) {
					CountStatistic(&InterfaceStatistics::icmpIgnored);
				}

				return;
			}
		}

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


	// True for a class D address, 224.0.0.0/4 (RFC 1112 section 4).
	static bool IsMulticastAddress(Ipv4Address destination) {
		return (destination.bytes[0] & 0xF0U) == 0xE0U;
	}


	static uint32 ToWord(Ipv4Address address) {
		return (static_cast<uint32>(address.bytes[0]) << 24U) | (static_cast<uint32>(address.bytes[1]) << 16U) |
			(static_cast<uint32>(address.bytes[2]) << 8U) | static_cast<uint32>(address.bytes[3]);
	}


	uint16 NextIdentification() {
		identification = static_cast<uint16>(identification + 1U);
		return identification;
	}


	// True when a slot is free for a new connection.
	bool HasFreeTcpSlot() const requires (tcpEnabled) {
		for (std::size_t index = 0U; index < tcpConnectionCount; ++index) {
			if (tcp.IsFree(index)) {
				return true;
			}
		}

		return false;
	}


	// The deadline of one busy connection, from its own deadline. A result of 0 is a segment that the link refused, since the pass before has sent
	// every segment that was due and the link took it: it is due in 1 ms. A segment that waits for the ARP reply of its next hop, or for a link
	// that is down, is not due by the connection: only its timers count. A link that is down sends nothing, and it calls the service handler when it
	// comes up, and the thread also wakes at least every tcpLinkDownWakeMs while such output waits.
	uint32 TcpDeadlineOf(std::size_t index, uint32 now) const requires (tcpEnabled) {
		const typename TcpTableType::Slot& slot = tcp.slots[index];
		bool linkDown = !link.IsLinkUp();
		uint32 deadline = slot.connection.MillisecondsToDeadline(now, linkDown || TcpHeldForArp(index));
		if (linkDown) {
			TcpConnection::TcpOutgoing outgoing;
			if (slot.connection.NextSegment(now, outgoing)) {
				deadline = Ticks::Sooner(deadline, tcpLinkDownWakeMs);
			}
		}

		return deadline == 0U ? 1U : deadline;
	}


	// True when the next segment of a connection waits for the ARP reply of its next hop: the next hop has a waiting packet, as TcpWaitsForArp
	// finds it after a pass. A half-open connection of a listener sends to the MAC of its SYN, with no ARP, so it is never held.
	bool TcpHeldForArp(std::size_t index) const requires (tcpEnabled) {
		if constexpr (tcpListenersEnabled) {
			MacAddress peerMac;
			if (tcp.HalfOpenPeerMac(index, peerMac)) {
				return false;
			}
		}

		const typename TcpTableType::Slot& slot = tcp.slots[index];
		Ipv4Address nextHop = SameNetwork(slot.remote.address, address, netmask) ? slot.remote.address : gateway;
		return HasPendingFor(nextHop);
	}


	bool HasPendingFor(Ipv4Address nextHop) const {
		for (const PendingPacket& slot : pending) {
			if (slot.used && slot.nextHop == nextHop) {
				return true;
			}
		}

		return false;
	}


	// The error of a connection, as its status reports it.
	ResultStatus TcpErrorOf(std::size_t index) const requires (tcpEnabled) {
		return tcp.slots[index].connection.Status().error;
	}


	// Adds one to a TCP counter, when the builder has Tcp() and Statistics(). Otherwise the call compiles to nothing.
	void CountTcpStatistic(uint32 TcpStatistics::* counter) {
		if constexpr (tcpStatisticsBuilt) {
			tcpStatistics.*counter = tcpStatistics.*counter + 1U;
		} else {
			static_cast<void>(counter);
		}
	}


	// Counts a connection that failed in this call: its error went from ok to another status. before is the error read before the call.
	void CountTcpFailure(ResultStatus before, std::size_t index) {
		if constexpr (tcpStatisticsBuilt) {
			if (before == ResultStatus::ok && TcpErrorOf(index) != ResultStatus::ok) {
				CountTcpStatistic(&TcpStatistics::connectionsFailed);
			}
		} else {
			static_cast<void>(before);
			static_cast<void>(index);
		}
	}


	// Every connection that is not closed fails with the given status, and sends nothing (an address change, or ClearAddress()). The TIME-WAIT
	// entries go too, since they carry the address of the old one.
	void FailTcpConnections(ResultStatus failure) requires (tcpEnabled) {
		if constexpr (tcpTimeWaitEnabled) {
			tcp.timeWait.Clear();
		}

		for (std::size_t index = 0U; index < tcpConnectionCount; ++index) {
			typename TcpTableType::Slot& slot = tcp.slots[index];
			if (!tcp.IsFree(index) && slot.connection.State() != TcpState::closed) {
				ResultStatus before = TcpErrorOf(index);
				slot.connection.Fail(failure);
				CountTcpFailure(before, index);
			}
		}

		ReturnFreeTcpBlocks();
	}


	// Gives back the blocks of the slots that are free and still hold them, when the builder has TcpBuffersFromAllocator. The memory goes back in the
	// call in which a slot becomes free. A slot becomes free only in a call that releases a handle (CloseTcp, AbortTcp), in CloseTcpListener, in an address
	// change (FailTcpConnections) and in Poll, which runs the timers and the arrivals of every slot; each of these calls ends with this one. The other
	// calls keep their slots held, so they cannot free one.
	void ReturnFreeTcpBlocks() requires (tcpEnabled) {
		if constexpr (tcpBuffersFromAllocator) {
			tcp.ReturnFreeBlocks();
		}
	}


	// Checks the ring sizes of a socket or a listener (TcpSocketSettings, TcpListenerSettings). Without TcpBuffersFromAllocator a size other than 0 is
	// notSupported, since the rings are the builder's. With it, each size is 0 or 536 to 65535, and anything else is invalidParameter.
	ResultStatus CheckTcpBufferBytes(uint32 sendBytes, uint32 receiveBytes) const requires (tcpEnabled) {
		if constexpr (tcpBuffersFromAllocator) {
			bool sendOk = sendBytes == 0U || (sendBytes >= MinimumTcpRingBytes && sendBytes <= MaximumTcpRingBytes);
			bool receiveOk = receiveBytes == 0U || (receiveBytes >= MinimumTcpRingBytes && receiveBytes <= MaximumTcpRingBytes);
			return sendOk && receiveOk ? ResultStatus::ok : ResultStatus::invalidParameter;
		} else {
			return sendBytes == 0U && receiveBytes == 0U ? ResultStatus::ok : ResultStatus::notSupported;
		}
	}


	// Removes the TIME-WAIT entries whose time has passed at now. Called at each poll, and before a call that looks at the entries (ConnectTcp and
	// ListenTcp), so that no lookup finds an entry after its time.
	void ExpireTimeWait(uint32 now) requires (tcpEnabled) {
		if constexpr (tcpTimeWaitEnabled) {
			tcp.timeWait.Expire(now, tcpTimeWaitLifetimeMs);
		}
	}


	// Runs the timers of every busy connection, then sends its output (RFC 9293 section 3.7 and 3.8). Called once per Poll().
	void RunTcpOutput(uint32 now) requires (tcpEnabled) {
		if constexpr (tcpTimeWaitEnabled) {
			ExpireTimeWait(now);
		}

		for (std::size_t index = 0U; index < tcpConnectionCount; ++index) {
			if (!tcp.IsFree(index)) {
				RunSlotOutput(index, now);
			}
		}
	}


	// The timers and the output of one busy connection: the same call that a changing call of the application makes, so that the change goes
	// out at once. Nothing is sent without an address (the connections were failed by then).
	void RunSlotOutput(std::size_t index, uint32 now) requires (tcpEnabled) {
		if (!hasAddress || tcp.IsFree(index)) {
			return;
		}

		typename TcpTableType::Slot& slot = tcp.slots[index];
		ResultStatus before = TcpErrorOf(index);
		slot.connection.RunTimers(now);
		SendSlotOutput(index, now);
		if constexpr (tcpTimeWaitEnabled) {
			SettleTimeWait(index, now);
		}

		CountTcpFailure(before, index);
	}


	// Moves a connection that the application has let go into the TIME-WAIT table, once its output is done: a connection in TIME-WAIT, or a released
	// one in FIN-WAIT-2 (ReleasedInFinWait2). The connection must have nothing to send: an ACK that the link refused keeps the slot until it goes out,
	// so the answer to the peer's last segment is never lost. The slot is free after the move. The entry keeps the times and the sequence numbers
	// of the connection, so the peer's segments are answered as the connection would answer them.
	void SettleTimeWait(std::size_t index, uint32 now) requires (tcpEnabled) {
		if constexpr (tcpTimeWaitEnabled) {
			typename TcpTableType::Slot& slot = tcp.slots[index];
			bool ends = slot.connection.State() == TcpState::timeWait || slot.connection.ReleasedInFinWait2();
			if (slot.handleHeld || !ends) {
				return;
			}

			TcpConnection::TcpOutgoing outgoing;
			if (slot.connection.NextSegment(now, outgoing)) {
				return;
			}

			TcpTimeWaitEntry entry;
			entry.remote = slot.remote;
			entry.localPort = slot.localPort;
			entry.sendNext = slot.connection.SendNext();
			entry.receiveNext = slot.connection.ReceiveNext();
			entry.receiveEdge = slot.connection.ReceiveEdge();
			entry.startMs = slot.connection.WaitStartMs();
			entry.peerFinAwaited = slot.connection.State() == TcpState::finWait2;
			entry.used = true;
			tcp.timeWait.Insert(entry, now);
			slot.connection.EndInTable();
		}
	}


	// Sends the segments that the connection asks for, one by one, until it has none, the ARP reply of the next hop is awaited, or the link refuses
	// one. A refused segment is not Sent, so it is asked for again on the next call, except an RST, which closes the connection even when the link
	// refuses it (RFC 9293 section 3.10.7.1: the connection goes, whether or not the reset arrives). The bound is the send ring's size and a few
	// control segments, so the call ends even when a segment is refused in a way that makes no progress.
	void SendSlotOutput(std::size_t index, uint32 now) requires (tcpEnabled) {
		typename TcpTableType::Slot& slot = tcp.slots[index];
		std::size_t limit = static_cast<std::size_t>(slot.connection.SendCapacity()) + controlSegmentAllowance;
		for (std::size_t attempt = 0U; attempt < limit; ++attempt) {
			TcpConnection::TcpOutgoing outgoing;
			if (!slot.connection.NextSegment(now, outgoing)) {
				return;
			}

			// A half-open connection of a listener answers the MAC address of its SYN's frame. The stack has not learned that address from ARP, so its
			// segments need no ARP reply, and they take no place of the pending table.
			MacAddress halfOpenMac;
			bool halfOpen = false;
			if constexpr (tcpListenersEnabled) {
				halfOpen = tcp.HalfOpenPeerMac(index, halfOpenMac);
			}

			if (outgoing.header.Has(TcpSegment::flagReset)) {
				static_cast<void>(SendReset(outgoing.header, slot.remote.address, halfOpen ? &halfOpenMac : nullptr));
				slot.connection.Sent(outgoing, now);
				continue;
			}

			if (!halfOpen && TcpWaitsForArp(slot.remote.address)) {
				return;
			}

			std::size_t headerLength = outgoing.header.HeaderSize();
			std::size_t total = headerLength + outgoing.dataLength;
			std::span<uint8> area = IpPayloadArea();
			if (area.size() < total) {
				return;
			}

			if (outgoing.dataLength > 0U) {
				uint32 copied = slot.connection.CopyData(outgoing, area.subspan(headerLength));
				if (copied != outgoing.dataLength) {
					return;
				}
			}

			Result<std::size_t> encoded = outgoing.header.EncodeHeader(address, slot.remote.address, area, outgoing.dataLength);
			if (encoded.IsErr()) {
				return;
			}

			ResultStatus sent = halfOpen ? SendIpv4ToMac(halfOpenMac, slot.remote.address, Ipv4Packet::protocolTcp, total)
				: SendIpv4InPlace(slot.remote.address, Ipv4Packet::protocolTcp, total);
			if (sent != ResultStatus::ok) {
				return;
			}

			CountTcpStatistic(&TcpStatistics::segmentsSent);
			if (outgoing.retransmission) {
				CountTcpStatistic(&TcpStatistics::segmentsRetransmitted);
			}

			slot.connection.Sent(outgoing, now);
		}
	}


	// True when the next hop of a TCP segment to destination has no ARP entry and a packet already waits for it. Such a segment is not queued
	// behind that packet. The pending table holds one packet by default, so a queued segment would take a second place for one connection, and
	// the SYN that waits would be doubled by its own retransmission. The connection's output ends here, as at a refusal of the link, and the
	// segment is asked for again on a later call.
	bool TcpWaitsForArp(Ipv4Address destination) {
		Ipv4Address nextHop = SameNetwork(destination, address, netmask) ? destination : gateway;
		MacAddress nextHopMac;
		if (arpCache.Lookup(nextHop, clockFunction(), nextHopMac)) {
			return false;
		}

		return FindPendingFor(nextHop) != nullptr;
	}


	// Sends a reset from our address to destination. With frameMac the frame goes to that MAC address, with no routing and no ARP, as the reset of a
	// segment for no connection goes (RFC 9293 section 3.10.7.1). Without it the route of SendIpv4InPlace is used, as the RST of AbortTcp() and of a
	// connection's output go. A reset that the link takes is counted in segmentsSent and in resetsSent here, so no caller counts it.
	ResultStatus SendReset(const TcpSegment& reset, Ipv4Address destination, const MacAddress* frameMac) {
		Result<std::size_t> encoded = reset.Encode(address, destination, IpPayloadArea());
		if (encoded.IsErr()) {
			return encoded.Error();
		}

		ResultStatus status = frameMac == nullptr ? SendIpv4InPlace(destination, Ipv4Packet::protocolTcp, encoded.Value())
			: SendIpv4ToMac(*frameMac, destination, Ipv4Packet::protocolTcp, encoded.Value());
		if (status == ResultStatus::ok) {
			CountSentReset();
		}

		return status;
	}


	// One TCP segment that IPv4 took, and that is a reset: counted in segmentsSent and in resetsSent.
	void CountSentReset() {
		CountTcpStatistic(&TcpStatistics::segmentsSent);
		CountTcpStatistic(&TcpStatistics::resetsSent);
	}


	// The sizes of a connection's segments (RFC 9293 section 3.7.1). sendRingBytes and receiveRingBytes are the rings of the connection: the builder's
	// sizes, or the socket's. We announce the smaller of the link's MTU less the 40 bytes of the two headers and the receive ring: a frame is read in
	// place in the link, so the transmit buffer does not limit what we receive. We send segments of at most the smallest of the MTU less 40, the
	// transmit buffer less 54 (the transmit buffer holds the segment's bytes) and half of the send ring. The half lets two full segments fit into the
	// ring. A peer that acknowledges every second segment then gets two full ones from us, so Nagle (RFC 9293 section 3.7.4) does not hold the second
	// one until the first is acknowledged, which would wait for the peer's delayed ACK. messageTooLong when either size is below the smallest segment
	// of a connection.
	ResultStatus TcpSegmentSizes(uint32& announced, uint32& sending, uint32 sendRingBytes, uint32 receiveRingBytes) requires (tcpEnabled) {
		uint32 linkSegment = link.GetMtu() > tcpHeaderBytes ? static_cast<uint32>(link.GetMtu()) - tcpHeaderBytes : 0U;
		announced = linkSegment < receiveRingBytes ? linkSegment : receiveRingBytes;
		uint32 sendable = static_cast<uint32>(transmitBufferSize - tcpFrameHeaderBytes);
		uint32 limit = linkSegment < sendable ? linkSegment : sendable;
		uint32 halfRing = sendRingBytes / 2U;
		sending = limit < halfRing ? limit : halfRing;
		if (announced < TcpConnection::minimumSegmentBytes || sending < TcpConnection::minimumSegmentBytes) {
			return ResultStatus::messageTooLong;
		}

		return ResultStatus::ok;
	}


	// The limits of a connection: the builder's timing settings, and the largest segment that it sends.
	TcpConnection::TcpLimits TcpLimitsFor(uint32 sending) const requires (tcpEnabled) {
		TcpConnection::TcpLimits limits;
		limits.minimumRetransmitMs = tcpMinimumRetransmitMs;
		limits.maximumSegmentLifetimeMs = tcpMaximumSegmentLifetimeMs;
		limits.giveUpMs = tcpGiveUpMs;
		limits.maximumSendSegmentBytes = static_cast<uint16>(sending);
		return limits;
	}


	// True when ConnectTcp could open a connection to the peer: a port that is not 0, an address that is neither ours nor a bad source, and a route,
	// which is the subnet or the gateway. ConnectTcp refuses the other peers, so a listener refuses their SYNs too.
	bool CanReachPeer(Endpoint peer) const requires (tcpListenersEnabled) {
		if (peer.port == 0U || peer.address == address || IsBadSourceAddress(peer.address)) {
			return false;
		}

		return SameNetwork(peer.address, address, netmask) || !gateway.IsZero();
	}


	// A SYN for no connection (RFC 9293 section 3.10.7.2) to the port of a listener opens a passive connection, and the call returns true. Without a
	// listener on the port it returns false, and the caller answers as for a closed port. A SYN from a peer that ConnectTcp could not reach is dropped,
	// and so is one that finds no room: the backlog of the listener is full, or no slot is free. Both are dropped in silence, so that the peer tries
	// again. A SYN that finds no room counts in connectionsDropped.
	// A TIME-WAIT entry that the SYN reopens (replacedEntry) gives the initial sequence number a floor: the new number lies after the entry's SND.NXT
	// (TcpTimeWaitTable::ReopenSequence). The entry is removed once the connection is claimed, and it stays when the SYN is dropped for no room.
	bool OpenFromSyn(const TcpSegment& syn, Endpoint peer, const MacAddress& peerMac, uint32 now, std::size_t replacedEntry) requires (tcpListenersEnabled) {
		std::size_t listenerIndex = listeners.FindPort(syn.destinationPort);
		if (listenerIndex == TcpListenerTableType::noListener) {
			return false;
		}

		if (!CanReachPeer(peer)) {
			return true;
		}

		const typename TcpListenerTableType::Entry& entry = listeners.entries[listenerIndex];
		uint8 listener = static_cast<uint8>(listenerIndex);
		uint32 sendBytes = entry.settings.sendBytes == 0U ? static_cast<uint32>(tcpSendBytes) : entry.settings.sendBytes;
		uint32 receiveBytes = entry.settings.receiveBytes == 0U ? static_cast<uint32>(tcpReceiveBytes) : entry.settings.receiveBytes;
		uint32 announced = 0U;
		uint32 sending = 0U;
		if (TcpSegmentSizes(announced, sending, sendBytes, receiveBytes) != ResultStatus::ok) {
			return true;
		}

		if (tcp.WaitingCount(listener, entry.generation) >= static_cast<std::size_t>(entry.settings.backlog)) {
			CountTcpStatistic(&TcpStatistics::connectionsDropped);
			return true;
		}

		uint32 initialSequence = tcp.ChooseInitialSequence(address, syn.destinationPort, peer, now);
		if constexpr (tcpTimeWaitEnabled) {
			if (replacedEntry != noTimeWaitEntry) {
				initialSequence = TcpTimeWaitTable<tcpTimeWaitEntries>::ReopenSequence(initialSequence, tcp.timeWait.entries[replacedEntry].sendNext);
			}
		}

		std::size_t index = tcp.ClaimForListener(syn.destinationPort, peer, listener, entry.generation, peerMac, sendBytes, receiveBytes);
		if (index == TcpTableType::noConnection) {
			CountTcpStatistic(&TcpStatistics::connectionsDropped);
			return true;
		}

		if constexpr (tcpTimeWaitEnabled) {
			if (replacedEntry != noTimeWaitEntry) {
				tcp.timeWait.Remove(replacedEntry);
			}
		}

		TcpSocketSettings socketSettings;
		socketSettings.noDelay = entry.settings.noDelay;
		socketSettings.connectTimeoutMs = entry.settings.handshakeTimeoutMs;
		socketSettings.keepAliveMs = entry.settings.keepAliveMs;
		socketSettings.localPort = syn.destinationPort;
		Endpoint local{ address, syn.destinationPort };
		tcp.slots[index].connection.OpenPassive(local, peer, initialSequence, syn, static_cast<uint16>(announced), socketSettings, TcpLimitsFor(sending), now);
		CountTcpStatistic(&TcpStatistics::connectionsOpened);
		RunSlotOutput(index, now);
		return true;
	}


	// A TCP segment that arrived (RFC 9293 section 3.10.7). It is checked (a bad checksum is counted in segmentsDroppedBadChecksum), then given to
	// the connection of its remote end and local port. A segment for no connection draws a reset, to the source MAC of its frame, unless it is
	// itself a reset. A segment to a broadcast or multicast address, or from a multicast source, is not for us and gets no answer.
	void HandleTcp(const Ipv4Packet& datagram, const MacAddress& sourceMac, const MacAddress& destinationMac) requires (tcpEnabled) {
		if (destinationMac == broadcastMac || IsMulticast(destinationMac) || IsMulticast(sourceMac) || IsBroadcastAddress(datagram.destination) ||
			IsMulticastAddress(datagram.destination)) {
			CountStatistic(&InterfaceStatistics::framesNotForUs);
			return;
		}

		Result<TcpSegment> decoded = TcpSegment::Decode(datagram.source, datagram.destination, datagram.payload);
		if (decoded.IsErr()) {
			if (decoded.Error() == ResultStatus::checksumMismatch) {
				CountTcpStatistic(&TcpStatistics::segmentsDroppedBadChecksum);
			} else {
				CountDecodeError(decoded.Error());
			}

			return;
		}

		const TcpSegment& segment = decoded.Value();
		CountTcpStatistic(&TcpStatistics::segmentsReceived);
		if (segment.Has(TcpSegment::flagReset)) {
			CountTcpStatistic(&TcpStatistics::resetsReceived);
		}

		uint32 now = clockFunction();
		Endpoint peer;
		peer.address = datagram.source;
		peer.port = segment.sourcePort;
		std::size_t index = tcp.FindConnection(peer, segment.destinationPort);
		if (index == TcpTableType::noConnection) {
			if constexpr (tcpTimeWaitEnabled) {
				std::size_t entry = tcp.timeWait.Find(peer, segment.destinationPort, now, tcpTimeWaitLifetimeMs);
				if (entry != noTimeWaitEntry) {
					HandleTimeWait(entry, segment, peer, sourceMac, now);
					return;
				}
			}

			if constexpr (tcpListenersEnabled) {
				if (segment.Has(TcpSegment::flagSyn) && !segment.Has(TcpSegment::flagAcknowledge) && !segment.Has(TcpSegment::flagReset) && OpenFromSyn(segment, peer, sourceMac, now, noTimeWaitEntry)) {
					return;
				}
			}

			TcpSegment reset;
			if (TcpSegment::ResetFor(segment, reset)) {
				static_cast<void>(SendReset(reset, datagram.source, &sourceMac));
			}

			return;
		}

		typename TcpTableType::Slot& slot = tcp.slots[index];
		ResultStatus before = TcpErrorOf(index);
		TcpSegment reset;
		if (slot.connection.Arrive(segment, now, reset)) {
			static_cast<void>(SendReset(reset, datagram.source, &sourceMac));
		}

		if constexpr (tcpListenersEnabled) {
			tcp.NoteEstablished(index);
		}

		CountTcpFailure(before, index);
		RunSlotOutput(index, now);
	}


	// A segment for an entry of the TIME-WAIT table (RFC 9293 section 3.10.7.4 and section 3.6.1). The entry checks the segment in the order of that
	// section, with the state that it kept: RCV.NXT, the right edge of the window that we advertised last, and SND.NXT.
	// 1. A RST at the exact RCV.NXT removes the entry. Another RST inside the window gets the ACK (RFC 5961 section 3), and one outside is dropped.
	// 2. A SYN after RCV.NXT, without ACK, to a port with a listener reopens the four-tuple (RFC 6191) when a connection has room, and removes the
	//    entry. With no room the SYN is dropped and the entry stays, so the peer's retry finds it again. Only an entry in TIME-WAIT reopens, not a
	//    released connection in FIN-WAIT-2. Without a listener the SYN is checked as any other segment.
	// 3. A segment that does not overlap the window is not acceptable: it is answered with the ACK <SEQ=SND.NXT><ACK=RCV.NXT>, and the entry stays.
	// 4. A SYN inside the window gets the ACK (RFC 5961 section 4). A peer that has restarted answers it with a RST at RCV.NXT, which removes the
	//    entry, and its next SYN opens a new connection. Any other segment without ACK is dropped.
	// 5. An acknowledgment number outside (SND.NXT - 65535, SND.NXT] is answered with the ACK. The send window is at most 65535 bytes, since the window
	//    scale is not used, so that bound is the one that RFC 5961 section 5 gives the connection, with its maximum send window.
	// 6. Text with new bytes, those at or after RCV.NXT and inside the window, draws a RST and ends the entry, since the application has released the
	//    connection (RFC 1122 section 4.2.2.13). Old text, which lies before RCV.NXT, is not new: it is answered with the ACK in step 3 or 7.
	// 7. The peer's FIN at RCV.NXT takes the FIN of a released connection in FIN-WAIT-2: the entry goes to TIME-WAIT with 2 MSL from now, and
	//    acknowledges the FIN. A repeated FIN is not acceptable (step 3) and gets its ACK, but it does not restart the time: a released connection
	//    does not restart its time (TcpConnection::ArriveSynchronized), so a peer cannot keep an entry for ever. A FIN that arrives after the entry
	//    has ended finds no entry, and draws a RST from the stack, which ends the peer's LAST-ACK.
	// Any other segment that is not bare gets the ACK. A bare segment (no SYN, no FIN and no text) is never answered, so two stacks that both hold
	// an entry cannot answer each other's ACKs for ever. The answers go to sourceMac, as the resets do: they never wait for ARP and never take a
	// pending place.
	void HandleTimeWait(std::size_t entryIndex, const TcpSegment& segment, Endpoint peer, const MacAddress& sourceMac, uint32 now) requires (tcpEnabled) {
		if constexpr (tcpTimeWaitEnabled) {
			TcpTimeWaitEntry entry = tcp.timeWait.entries[entryIndex];
			bool bare = !segment.Has(TcpSegment::flagSyn) && !segment.Has(TcpSegment::flagFin) && segment.data.empty();
			if (segment.Has(TcpSegment::flagReset)) {
				if (segment.sequence == entry.receiveNext) {
					tcp.timeWait.Remove(entryIndex);
				} else if (TimeWaitAccepts(entry, segment)) {
					SendTimeWaitAcknowledgment(entry, sourceMac);
				}

				return;
			}

			if constexpr (tcpListenersEnabled) {
				if (!entry.peerFinAwaited && segment.Has(TcpSegment::flagSyn) && !segment.Has(TcpSegment::flagAcknowledge) && TcpSequence::Before(entry.receiveNext, segment.sequence)) {
					if (OpenFromSyn(segment, peer, sourceMac, now, entryIndex)) {
						return;
					}
				}
			}

			if (!TimeWaitAccepts(entry, segment)) {
				if (!bare) {
					SendTimeWaitAcknowledgment(entry, sourceMac);
				}

				return;
			}

			if (segment.Has(TcpSegment::flagSyn)) {
				SendTimeWaitAcknowledgment(entry, sourceMac);
				return;
			}

			if (!segment.Has(TcpSegment::flagAcknowledge)) {
				return;
			}

			bool ackInRange = TcpSequence::Before(entry.sendNext - 65535U, segment.acknowledgment) && TcpSequence::AtOrBefore(segment.acknowledgment, entry.sendNext);
			if (!ackInRange) {
				if (!bare) {
					SendTimeWaitAcknowledgment(entry, sourceMac);
				}

				return;
			}

			uint32 dataEnd = segment.sequence + static_cast<uint32>(segment.data.size());
			uint32 newStart = TcpSequence::Later(segment.sequence, entry.receiveNext);
			uint32 newLimit = TcpSequence::Before(dataEnd, entry.receiveEdge) ? dataEnd : entry.receiveEdge;
			if (TcpSequence::Before(newStart, newLimit)) {
				TcpSegment reset;
				reset.sourcePort = entry.localPort;
				reset.destinationPort = peer.port;
				reset.sequence = entry.sendNext;
				reset.flags = TcpSegment::flagReset;
				static_cast<void>(SendReset(reset, peer.address, &sourceMac));
				tcp.timeWait.Remove(entryIndex);
				return;
			}

			if (entry.peerFinAwaited && segment.Has(TcpSegment::flagFin) && dataEnd == entry.receiveNext) {
				entry.receiveNext = entry.receiveNext + 1U;
				entry.peerFinAwaited = false;
				entry.startMs = now;
				tcp.timeWait.entries[entryIndex] = entry;
				SendTimeWaitAcknowledgment(entry, sourceMac);
				return;
			}

			if (!bare) {
				SendTimeWaitAcknowledgment(entry, sourceMac);
			}
		}
	}


	// The sequence check of RFC 9293 section 3.10.7.4 for an entry, as the connection makes it (TcpConnection::Acceptable): with no window only the
	// exact RCV.NXT is acceptable, and otherwise a segment that starts or ends inside the window [RCV.NXT, edge) is.
	static bool TimeWaitAccepts(const TcpTimeWaitEntry& entry, const TcpSegment& segment) {
		uint32 window = TimeWaitWindow(entry);
		if (window == 0U) {
			return segment.sequence == entry.receiveNext;
		}

		uint32 length = segment.SequenceLength();
		if (length == 0U) {
			return TcpSequence::AtOrBefore(entry.receiveNext, segment.sequence) && TcpSequence::Before(segment.sequence, entry.receiveEdge);
		}

		uint32 lastByte = segment.sequence + length - 1U;
		bool startsInside = TcpSequence::AtOrBefore(entry.receiveNext, segment.sequence) && TcpSequence::Before(segment.sequence, entry.receiveEdge);
		bool endsInside = TcpSequence::AtOrBefore(entry.receiveNext, lastByte) && TcpSequence::Before(lastByte, entry.receiveEdge);
		return startsInside || endsInside;
	}


	// RCV.WND of an entry: the edge less RCV.NXT, and zero when RCV.NXT has passed the edge.
	static uint32 TimeWaitWindow(const TcpTimeWaitEntry& entry) {
		if (!TcpSequence::Before(entry.receiveNext, entry.receiveEdge)) {
			return 0U;
		}

		return entry.receiveEdge - entry.receiveNext;
	}


	// The ACK of a TIME-WAIT entry, <SEQ=SND.NXT><ACK=RCV.NXT> with the window that we advertised last, as a connection's ACK carries it. It goes to the
	// MAC address of the frame that it answers, with no ARP and no pending place (see HandleTimeWait). It counts in segmentsSent, as the others do.
	void SendTimeWaitAcknowledgment(const TcpTimeWaitEntry& entry, const MacAddress& sourceMac) requires (tcpEnabled) {
		TcpSegment acknowledgment;
		acknowledgment.sourcePort = entry.localPort;
		acknowledgment.destinationPort = entry.remote.port;
		acknowledgment.sequence = entry.sendNext;
		acknowledgment.acknowledgment = entry.receiveNext;
		acknowledgment.flags = TcpSegment::flagAcknowledge;
		acknowledgment.window = static_cast<uint16>(TimeWaitWindow(entry));
		Result<std::size_t> encoded = acknowledgment.Encode(address, entry.remote.address, IpPayloadArea());
		if (encoded.IsErr()) {
			return;
		}

		if (SendIpv4ToMac(sourceMac, entry.remote.address, Ipv4Packet::protocolTcp, encoded.Value()) == ResultStatus::ok) {
			CountTcpStatistic(&TcpStatistics::segmentsSent);
		}
	}


	// An ICMP Destination Unreachable that quotes a TCP segment of ours (RFC 1122 section 4.2.3.9, RFC 5927). The quoted segment must name one of
	// our connections, and its sequence number must be in flight (QuotedSequenceInFlight), or the error is ignored. Codes 0, 1 and 5 are soft
	// errors with networkIsUnreachable. Codes 2 and 3 refuse an opening (SYN-SENT), and are soft errors otherwise. Code 4 lowers the segment size
	// (RFC 1191), to the next-hop MTU less 40, with the MTU read as at least 576: the segment of 536 bytes that every host must take (RFC 9293
	// section 3.7.1) and the 40 bytes of the headers. Returns false when the message is ignored, so the caller counts it in icmpIgnored.
	bool HandleTcpIcmp(const Ipv4Packet& datagram, const IcmpPacket& message) requires (tcpEnabled) {
		std::span<const uint8> quoted = message.data;
		if (quoted.size() < Ipv4Packet::minimumHeaderSize) {
			return false;
		}

		std::size_t quotedHeaderLength = static_cast<std::size_t>(quoted[0] & 0x0FU) * 4U;
		if (quotedHeaderLength < Ipv4Packet::minimumHeaderSize || quoted.size() < quotedHeaderLength + icmpQuotedTransportBytes || quoted[9] != Ipv4Packet::protocolTcp) {
			return false;
		}

		Ipv4Address quotedSource = AddressCodec::GetIpv4Address(quoted, 12U);
		Ipv4Address quotedDestination = AddressCodec::GetIpv4Address(quoted, 16U);
		if (!hasAddress || quotedSource != address) {
			return false;
		}

		uint16 localPort = ByteOrderCodec::Get<uint16, ByteOrder::big>(quoted, quotedHeaderLength);
		uint16 remotePort = ByteOrderCodec::Get<uint16, ByteOrder::big>(quoted, quotedHeaderLength + 2U);
		uint32 sequence = ByteOrderCodec::Get<uint32, ByteOrder::big>(quoted, quotedHeaderLength + 4U);
		Endpoint peer;
		peer.address = quotedDestination;
		peer.port = remotePort;
		std::size_t index = tcp.FindConnection(peer, localPort);
		if (index == TcpTableType::noConnection) {
			return false;
		}

		typename TcpTableType::Slot& slot = tcp.slots[index];
		if (!slot.connection.QuotedSequenceInFlight(sequence)) {
			return false;
		}

		ResultStatus before = TcpErrorOf(index);
		uint8 code = message.code;
		if (code == IcmpPacket::codeNetworkUnreachable || code == IcmpPacket::codeHostUnreachable || code == IcmpPacket::codeSourceRouteFailed) {
			slot.connection.SoftError(ResultStatus::networkIsUnreachable);
		} else if (code == IcmpPacket::codeProtocolUnreachable || code == IcmpPacket::codePortUnreachable) {
			if (slot.connection.State() == TcpState::synSent) {
				slot.connection.Fail(ResultStatus::connectionRefused);
			} else {
				slot.connection.SoftError(ResultStatus::connectionRefused);
			}
		} else if (code == IcmpPacket::codeFragmentationNeeded) {
			uint16 nextHopMtu = IcmpPacket::NextHopMtuOf(datagram.payload);
			if (nextHopMtu < ipv4MinimumMtu) {
				return false;
			}

			uint32 effectiveMtu = nextHopMtu < tcpMinimumMtu ? tcpMinimumMtu : static_cast<uint32>(nextHopMtu);
			slot.connection.LowerSegmentSize(static_cast<uint16>(effectiveMtu - tcpHeaderBytes));
		} else {
			return false;
		}

		CountTcpFailure(before, index);
		return true;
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


	// Adds one to a UDP counter, when the builder has Udp() and Statistics(). Otherwise the call compiles to nothing.
	void CountUdpStatistic(uint32 UdpStatistics::* counter) {
		if constexpr (udpStatisticsBuilt) {
			udpStatistics.*counter = udpStatistics.*counter + 1U;
		} else {
			static_cast<void>(counter);
		}
	}
};


}
