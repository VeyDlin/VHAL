#pragma once
// The builder of the TCP/IP interface, in the style of the MQTT client builder: every method returns a modified copy, and the interface takes
// the whole chain as one constant expression, as in TcpIp::Interface<+[]{ return TcpIp::InterfaceBuilder().Clock<&fn>()...; }>. The clock is
// required, and so is Random<&fn>() with Tcp(). The other settings have defaults. A missing part, or a value that the interface cannot work
// with, fails the build with a Require message that starts with "TcpIp: " (Utilities/CompileTime/Require.h).
//
// The clock is a function pointer, a template argument, so the interface's time source is known at compile time, and Clock() changes the
// type of the builder. Statistics() changes it too: the counters are a member only when it is chosen, so an interface without them costs
// nothing. The numbers are kept in InterfaceSettings.
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/MillisecondClock.h>
#include <Protocols/Network/TcpIp/TcpSocket.h>
#include <Protocols/Network/TcpIp/UdpSocket.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <cstddef>


namespace TcpIp {


// The numbers that the interface is built with. The defaults are the ones of the wiki page.
struct InterfaceSettings {
	// The number of entries of the ARP cache. Each is an address and a MAC address (ArpCacheTable.h).
	std::size_t arpCacheEntries = 4U;

	// The number of outgoing IPv4 packets that may wait for an ARP reply at once. Each waiting frame takes one transmit-sized buffer.
	std::size_t arpPendingFrames = 1U;

	// The size of the buffers that hold a frame, in bytes: the frame that is sent, the datagram it carries and the payload of an
	// echo reply. A frame is never larger than this, and never smaller than the 60-byte minimum.
	std::size_t transmitBufferSize = EthernetLink::MaxFrameSize;

	// The number of UDP sockets. Zero is no UDP module: Udp() sets it, and without it the interface holds no UDP storage.
	std::size_t udpSockets = 0U;

	// The bytes of the receive queue of each UDP socket, record headers included (UdpSocket.h). Udp() sets it; 1536 by default.
	std::size_t udpReceiveBytes = 1536U;

	// The multicast memberships of the interface, of all its sockets together. Zero is no multicast: MulticastGroups() sets it.
	std::size_t multicastGroups = 0U;

	// The least time between two Port Unreachable messages, in milliseconds (RFC 1122 section 3.2.2). IcmpErrorInterval() sets it.
	uint32 icmpErrorIntervalMs = 100U;

	// The DHCP client's hooks in the interface (DhcpClient.h). Dhcp() sets it; it needs Udp(). Off, the interface has none of that code.
	bool dhcpEnabled = false;

	// The DHCP server's hooks (DhcpServer.h). DhcpServer() sets it; it needs Udp(). Off, the interface has none of that code.
	bool dhcpServerEnabled = false;

	// The TCP connections of the interface (TcpConnectionTable.h). Tcp() sets it; zero is no TCP module, and the interface then holds no TCP storage.
	std::size_t tcpConnections = 0U;

	// The bytes of the send ring and of the receive ring of each connection. Tcp() sets them; 2048 by default.
	std::size_t tcpSendBytes = 2048U;
	std::size_t tcpReceiveBytes = 2048U;

	// The smallest retransmission time-out, in milliseconds (RFC 6298 section 2.4). TcpMinimumRetransmitMs() sets it; 1000 by default.
	uint32 tcpMinimumRetransmitMs = 1000U;

	// The maximum segment lifetime, in milliseconds (RFC 9293 section 3.4.2): TIME-WAIT lasts 2 MSL. TcpMaximumSegmentLifetimeMs() sets it; 30000
	// by default.
	uint32 tcpMaximumSegmentLifetimeMs = 30000U;

	// The time without progress after which a connection gives up, in milliseconds (RFC 1122 section 4.2.3.5). TcpGiveUpMs() sets it; 100000 by
	// default.
	uint32 tcpGiveUpMs = 100000U;

	// The ranges of out-of-order text of each connection. TcpOutOfOrder() sets it; zero is off, and then the connections have none of that code.
	std::size_t tcpOutOfOrderRanges = 0U;

	// The TCP listeners of the interface (TcpListenerTable.h). TcpListeners() sets it; zero is no listener, and the interface then holds no listener
	// storage and no code for them.
	std::size_t tcpListeners = 0U;

	// The TIME-WAIT entries of the TCP module (TcpTimeWaitTable.h). Tcp() alone gives 4 entries, and TcpTimeWait() sets the count and marks it
	// chosen, so that Check() refuses it without Tcp() whatever the order of the calls. Zero is no table.
	std::size_t tcpTimeWaitEntries = 4U;
	bool tcpTimeWaitChosen = false;

	// The rings of the connections come from the IPinnedAllocator given with SetTcpAllocator, not from the table. TcpBuffersFromAllocator() sets it;
	// it needs Tcp(). Off, the table holds the rings, and the connections have no allocator code.
	bool tcpBuffersFromAllocator = false;
};


// The smallest frame that the interface builds: the padded Ethernet frame of EthernetFrame::Encode (minimumFrameSize).
inline constexpr std::size_t MinimumTransmitBufferSize = 60U;

// The smallest transmit buffer that Tcp() accepts: the 54 bytes of the Ethernet, IPv4 and TCP headers, and the 536 bytes that every host must
// take (RFC 9293 section 3.7.1), so that a segment of the default size always fits.
inline constexpr std::size_t MinimumTcpTransmitBufferSize = 590U;

// The bytes of a TCP ring that Tcp() accepts: at least 536, the segment that every host must take, and at most 65535, the largest window
// of the 16-bit field of the header (the window scale is not used).
inline constexpr std::size_t MinimumTcpRingBytes = 536U;
inline constexpr std::size_t MaximumTcpRingBytes = 65535U;

// The connections of one interface: a handle keeps the index of its connection in a byte, so there are at most 32.
inline constexpr std::size_t MaximumTcpConnections = 32U;

// The out-of-order ranges of one connection (TcpOutOfOrder): at most 16, the largest count that TcpConnection.h accepts.
inline constexpr std::size_t MaximumTcpOutOfOrderRanges = 16U;

// The listeners of one interface: a listener handle keeps its index in a byte, and each listener takes at least one connection of the table.
inline constexpr std::size_t MaximumTcpListeners = 16U;

// The TIME-WAIT entries of the interface: a count that a byte holds, so at most 255 (TcpTimeWaitTable.h).
inline constexpr std::size_t MaximumTcpTimeWaitEntries = 255U;


template <uint32 (*ClockFn)() = nullptr, bool StatisticsEnabled = false, uint32 (*RandomFn)() = nullptr>
class InterfaceBuilder {
public:
	// The clock that the interface reads its time from, in milliseconds. nullptr until Clock<Fn>() is called.
	static constexpr uint32 (*clockFunction)() = ClockFn;

	// True when Statistics() was called, so the interface keeps the counters.
	static constexpr bool statisticsEnabled = StatisticsEnabled;

	// The function that gives the random words of the TCP module: the secret of the initial sequence numbers and of the ports. nullptr until
	// Random<Fn>() is called.
	static constexpr uint32 (*randomFunction)() = RandomFn;


private:
	InterfaceSettings settings{};


public:
	constexpr InterfaceBuilder() = default;


	explicit constexpr InterfaceBuilder(const InterfaceSettings& given) : settings(given) {
	}


	// The clock: a function that returns milliseconds as uint32 or uint64, for example System::GetMs. Required. A uint64 clock is cut to its
	// low 32 bits (Protocols/Network/MillisecondClock.h); the interface takes wrap-safe differences of its values.
	template <auto (*Fn)()>
	constexpr InterfaceBuilder<MillisecondClock<Fn>(), StatisticsEnabled, RandomFn> Clock() const {
		return InterfaceBuilder<MillisecondClock<Fn>(), StatisticsEnabled, RandomFn>(settings);
	}


	// The source of the random words of the TCP module: a function that returns 32 random bits. Required by Tcp(). It is called at the first
	// connection and not before, since a generator may not run yet at the builder's time.
	template <uint32 (*Fn)()>
	constexpr InterfaceBuilder<ClockFn, StatisticsEnabled, Fn> Random() const {
		return InterfaceBuilder<ClockFn, StatisticsEnabled, Fn>(settings);
	}


	// The opt-in counters of InterfaceStatistics (Interface.h). Without this call the interface keeps none, and its size is smaller.
	constexpr InterfaceBuilder<ClockFn, true, RandomFn> Statistics() const {
		return InterfaceBuilder<ClockFn, true, RandomFn>(settings);
	}


	// The number of entries of the ARP cache. Default 4. At least 1.
	constexpr InterfaceBuilder ArpCache(std::size_t entries) const {
		Require<"TcpIp: ArpCache() needs at least 1 entry">(entries >= 1U);
		InterfaceBuilder next = *this;
		next.settings.arpCacheEntries = entries;
		return next;
	}


	// The number of outgoing IPv4 packets that may wait for an ARP reply at once. Default 1. At least 1: with none, a packet to an address that
	// is not in the cache could not wait for its reply, and nothing would be sent to it.
	constexpr InterfaceBuilder ArpPending(std::size_t frames) const {
		Require<"TcpIp: ArpPending() needs at least 1 frame">(frames >= 1U);
		InterfaceBuilder next = *this;
		next.settings.arpPendingFrames = frames;
		return next;
	}


	// The size of the transmit buffers, in bytes. Default is the largest Ethernet frame, EthernetLink::MaxFrameSize. From the 60-byte minimum
	// frame up to that largest frame.
	constexpr InterfaceBuilder TransmitBufferSize(std::size_t bytes) const {
		Require<"TcpIp: TransmitBufferSize() is below the 60-byte minimum frame">(bytes >= MinimumTransmitBufferSize);
		Require<"TcpIp: TransmitBufferSize() is above the largest Ethernet frame of EthernetLink::MaxFrameSize bytes">(
			bytes <= EthernetLink::MaxFrameSize);
		InterfaceBuilder next = *this;
		next.settings.transmitBufferSize = bytes;
		return next;
	}


	// The UDP module (UdpSocket.h): the number of sockets, and the bytes of each socket's receive queue. At least one socket, at most 255, since a
	// handle keeps the socket's index in a byte. The queue holds at least one datagram of one byte, with its record header.
	constexpr InterfaceBuilder Udp(std::size_t sockets, std::size_t receiveBytesPerSocket = 1536U) const {
		Require<"TcpIp: Udp() needs at least 1 socket">(sockets >= 1U);
		Require<"TcpIp: Udp() takes at most 255 sockets">(sockets <= 255U);
		Require<"TcpIp: Udp() needs a receive queue of at least one 1-byte datagram with its 8-byte record header">(
			receiveBytesPerSocket >= UdpMinimumReceiveBytes);
		InterfaceBuilder next = *this;
		next.settings.udpSockets = sockets;
		next.settings.udpReceiveBytes = receiveBytesPerSocket;
		return next;
	}


	// The multicast memberships of the interface, of all its UDP sockets together. Default 4. Off unless this is called. It needs Udp().
	constexpr InterfaceBuilder MulticastGroups(std::size_t count = 4U) const {
		Require<"TcpIp: MulticastGroups() needs at least 1 group">(count >= 1U);
		InterfaceBuilder next = *this;
		next.settings.multicastGroups = count;
		return next;
	}


	// The DHCP client's hooks (DhcpClient.h): a UDP socket that the client marks may send from 0.0.0.0 to the limited broadcast, and receive while
	// the interface has no address. Off unless this is called, and then the interface has none of that code. It needs Udp(), which Check() enforces.
	constexpr InterfaceBuilder Dhcp() const {
		InterfaceBuilder next = *this;
		next.settings.dhcpEnabled = true;
		return next;
	}


	// The DHCP server's hooks (DhcpServer.h): a UDP socket that the server marks receives a datagram from 0.0.0.0 to the limited broadcast, and
	// sends to a MAC address that the server gives. Off unless this is called, and then the interface has none of that code. It needs Udp(), which
	// Check() enforces.
	constexpr InterfaceBuilder DhcpServer() const {
		InterfaceBuilder next = *this;
		next.settings.dhcpServerEnabled = true;
		return next;
	}


	// The least time between two Port Unreachable messages, in milliseconds. Default 100. Zero sends every one.
	constexpr InterfaceBuilder IcmpErrorInterval(uint32 milliseconds) const {
		InterfaceBuilder next = *this;
		next.settings.icmpErrorIntervalMs = milliseconds;
		return next;
	}


	// The TCP module (TcpConnectionTable.h): the connections, and the bytes of the send and receive ring of each one. Off unless this is called.
	// Between 1 and 32 connections, and each ring between 536 and 65535 bytes. It needs Random<Fn>() and a transmit buffer of at least 590 bytes,
	// which Check() enforces. The timing settings below apply to the connections only.
	constexpr InterfaceBuilder Tcp(std::size_t connections = 1U, std::size_t sendBytes = 2048U, std::size_t receiveBytes = 2048U) const {
		Require<"TcpIp: Tcp() needs at least 1 connection">(connections >= 1U);
		Require<"TcpIp: Tcp() takes at most 32 connections">(connections <= MaximumTcpConnections);
		Require<"TcpIp: Tcp() needs a send ring of at least 536 bytes">(sendBytes >= MinimumTcpRingBytes);
		Require<"TcpIp: Tcp() takes a send ring of at most 65535 bytes">(sendBytes <= MaximumTcpRingBytes);
		Require<"TcpIp: Tcp() needs a receive ring of at least 536 bytes">(receiveBytes >= MinimumTcpRingBytes);
		Require<"TcpIp: Tcp() takes a receive ring of at most 65535 bytes">(receiveBytes <= MaximumTcpRingBytes);
		InterfaceBuilder next = *this;
		next.settings.tcpConnections = connections;
		next.settings.tcpSendBytes = sendBytes;
		next.settings.tcpReceiveBytes = receiveBytes;
		return next;
	}


	// The out-of-order text of each connection (RFC 9293 section 3.10.7.4 leaves it to the implementation): the bytes beyond RCV.NXT are kept in the
	// receive ring, up to ranges separate runs of them. Default off. From 1 to 16 ranges, and it needs Tcp(), which Check() enforces.
	constexpr InterfaceBuilder TcpOutOfOrder(std::size_t ranges = 4U) const {
		Require<"TcpIp: TcpOutOfOrder() needs at least 1 range">(ranges >= 1U);
		Require<"TcpIp: TcpOutOfOrder() takes at most 16 ranges">(ranges <= MaximumTcpOutOfOrderRanges);
		InterfaceBuilder next = *this;
		next.settings.tcpOutOfOrderRanges = ranges;
		return next;
	}


	// The smallest retransmission time-out, in milliseconds (RFC 6298 section 2.4). Default 1000. From 200 to 60000.
	constexpr InterfaceBuilder TcpMinimumRetransmitMs(uint32 milliseconds) const {
		Require<"TcpIp: TcpMinimumRetransmitMs() needs at least 200 ms">(milliseconds >= 200U);
		Require<"TcpIp: TcpMinimumRetransmitMs() takes at most 60000 ms">(milliseconds <= 60000U);
		InterfaceBuilder next = *this;
		next.settings.tcpMinimumRetransmitMs = milliseconds;
		return next;
	}


	// The maximum segment lifetime, in milliseconds (RFC 9293 section 3.4.2): TIME-WAIT lasts 2 MSL. Default 30000. At least 1, and at most half
	// of MaximumTcpIntervalMs, so that 2 MSL fits in 32 bits.
	constexpr InterfaceBuilder TcpMaximumSegmentLifetimeMs(uint32 milliseconds) const {
		Require<"TcpIp: TcpMaximumSegmentLifetimeMs() needs at least 1 ms">(milliseconds >= 1U);
		Require<"TcpIp: TcpMaximumSegmentLifetimeMs() takes at most 1073741823 ms">(milliseconds <= MaximumTcpIntervalMs / 2U);
		InterfaceBuilder next = *this;
		next.settings.tcpMaximumSegmentLifetimeMs = milliseconds;
		return next;
	}


	// The time without progress after which a connection gives up, in milliseconds (RFC 1122 section 4.2.3.5). Default 100000. From 1000 to
	// MaximumTcpIntervalMs.
	constexpr InterfaceBuilder TcpGiveUpMs(uint32 milliseconds) const {
		Require<"TcpIp: TcpGiveUpMs() needs at least 1000 ms">(milliseconds >= 1000U);
		Require<"TcpIp: TcpGiveUpMs() takes at most 2147483647 ms">(milliseconds <= MaximumTcpIntervalMs);
		InterfaceBuilder next = *this;
		next.settings.tcpGiveUpMs = milliseconds;
		return next;
	}


	// The TCP listeners (TcpListenerTable.h): the number of ports that a caller may listen on at once. Between 1 and 16. Off unless this is called.
	// It needs Tcp(), which Check() enforces. A listener takes its connections from the table of Tcp().
	constexpr InterfaceBuilder TcpListeners(std::size_t count = 1U) const {
		Require<"TcpIp: TcpListeners() needs at least 1 listener">(count >= 1U);
		Require<"TcpIp: TcpListeners() takes at most 16 listeners">(count <= MaximumTcpListeners);
		InterfaceBuilder next = *this;
		next.settings.tcpListeners = count;
		return next;
	}


	// The TIME-WAIT table of the TCP module (TcpTimeWaitTable.h): the four-tuples of connections that have ended, kept so that their slots are free
	// at once. From 0 to 255 entries; zero leaves the table out, and then a slot in TIME-WAIT waits for its own 2 MSL as it does without it. It needs
	// Tcp(), which Check() enforces. Tcp() alone gives 4 entries.
	constexpr InterfaceBuilder TcpTimeWait(std::size_t entries = 4U) const {
		Require<"TcpIp: TcpTimeWait() takes at most 255 entries">(entries <= MaximumTcpTimeWaitEntries);
		InterfaceBuilder next = *this;
		next.settings.tcpTimeWaitEntries = entries;
		next.settings.tcpTimeWaitChosen = true;
		return next;
	}


	// The rings of the TCP connections come from an IPinnedAllocator (IPinnedAllocator.h), which the application gives to the interface with
	// SetTcpAllocator() before the first connection. A connection takes two pinned blocks when it is claimed, one for each ring, and gives them back
	// when its slot is free. The sizes of the rings are then the socket's settings, or the Tcp() sizes when those are 0. Off unless this is called,
	// and then the table holds the rings and the interface has no allocator code. It needs Tcp(), which Check() enforces.
	constexpr InterfaceBuilder TcpBuffersFromAllocator() const {
		InterfaceBuilder next = *this;
		next.settings.tcpBuffersFromAllocator = true;
		return next;
	}


	constexpr InterfaceSettings GetSettings() const {
		return settings;
	}


	// Calls Require for each part that is missing. The interface calls it in a constant expression, so a missing part fails the build.
	constexpr bool Check() const {
		Require<"TcpIp: Clock<&fn>() is missing: the interface reads its time from it, for example .Clock<&NowMs>()">(ClockFn != nullptr);
		Require<"TcpIp: MulticastGroups() needs Udp(): the groups are joined by UDP sockets">(
			settings.multicastGroups == 0U || settings.udpSockets > 0U);
		Require<"TcpIp: Dhcp() needs Udp(): the DHCP client's socket is a UDP socket">(!settings.dhcpEnabled || settings.udpSockets > 0U);
		Require<"TcpIp: DhcpServer() needs Udp(): the server's socket is a UDP socket">(!settings.dhcpServerEnabled || settings.udpSockets > 0U);
		Require<"TcpIp: Tcp() needs Random<&fn>(): the initial sequence numbers and the ports are drawn from it">(
			settings.tcpConnections == 0U || RandomFn != nullptr);
		Require<"TcpIp: Tcp() needs a transmit buffer of at least 590 bytes: 54 bytes of headers and the 536 bytes that every host must take">(
			settings.tcpConnections == 0U || settings.transmitBufferSize >= MinimumTcpTransmitBufferSize);
		Require<"TcpIp: TcpOutOfOrder() needs Tcp(): the ranges belong to the connections">(
			settings.tcpOutOfOrderRanges == 0U || settings.tcpConnections > 0U);
		Require<"TcpIp: TcpListeners() needs Tcp(): a listener takes its connections from the table of Tcp()">(
			settings.tcpListeners == 0U || settings.tcpConnections > 0U);
		Require<"TcpIp: TcpTimeWait() needs Tcp(): the entries belong to the connections">(
			!settings.tcpTimeWaitChosen || settings.tcpConnections > 0U);
		Require<"TcpIp: TcpBuffersFromAllocator() needs Tcp(): the buffers belong to the connections">(
			!settings.tcpBuffersFromAllocator || settings.tcpConnections > 0U);
		return true;
	}
};


}
