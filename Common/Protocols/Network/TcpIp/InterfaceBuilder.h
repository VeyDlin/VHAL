#pragma once
// The builder of the TCP/IP interface, in the style of the MQTT client builder: every method returns a modified copy, and the interface takes
// the whole chain as one constant expression, as in TcpIp::Interface<+[]{ return TcpIp::InterfaceBuilder().Clock<&fn>()...; }>. The clock is
// required. The other settings have defaults. A missing part, or a value that the interface cannot work with, fails the build with a Require
// message that starts with "TcpIp: " (Utilities/CompileTime/Require.h).
//
// The clock is a function pointer, a template argument, so the interface's time source is known at compile time, and Clock() changes the
// type of the builder. Statistics() changes it too: the counters are a member only when it is chosen, so an interface without them costs
// nothing. The numbers are kept in InterfaceSettings.
#include <Protocols/Network/EthernetLink.h>
#include <Protocols/Network/TcpIp/UdpReceiveQueue.h>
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

	// The bytes of the receive queue of each UDP socket, record headers included (UdpReceiveQueue.h). Udp() sets it; 1536 by default.
	std::size_t udpReceiveBytes = 1536U;

	// The multicast memberships of the interface, of all its sockets together. Zero is no multicast: MulticastGroups() sets it.
	std::size_t multicastGroups = 0U;

	// The least time between two Port Unreachable messages, in milliseconds (RFC 1122 section 3.2.2). IcmpErrorInterval() sets it.
	uint32 icmpErrorIntervalMs = 100U;

	// The DHCP client's hooks in the interface (DhcpClient.h). Dhcp() sets it; it needs Udp(). Off, the interface has none of that code.
	bool dhcpEnabled = false;

	// The DHCP server's hooks (DhcpServer.h). DhcpServer() sets it; it needs Udp(). Off, the interface has none of that code.
	bool dhcpServerEnabled = false;
};


// The smallest frame that the interface builds: the padded Ethernet frame of EthernetFrame::Encode (minimumFrameSize).
inline constexpr std::size_t MinimumTransmitBufferSize = 60U;


template <uint32 (*ClockFn)() = nullptr, bool StatisticsEnabled = false>
class InterfaceBuilder {
public:
	// The clock that the interface reads its time from, in milliseconds. nullptr until Clock<Fn>() is called.
	static constexpr uint32 (*clockFunction)() = ClockFn;

	// True when Statistics() was called, so the interface keeps the counters.
	static constexpr bool statisticsEnabled = StatisticsEnabled;


private:
	InterfaceSettings settings{};


public:
	constexpr InterfaceBuilder() = default;


	explicit constexpr InterfaceBuilder(const InterfaceSettings& given) : settings(given) {
	}


	// The clock: a function that returns milliseconds as uint32. Required. The interface takes wrap-safe differences of its values.
	template <uint32 (*Fn)()>
	constexpr InterfaceBuilder<Fn, StatisticsEnabled> Clock() const {
		return InterfaceBuilder<Fn, StatisticsEnabled>(settings);
	}


	// The opt-in counters of InterfaceStatistics (Interface.h). Without this call the interface keeps none, and its size is smaller.
	constexpr InterfaceBuilder<ClockFn, true> Statistics() const {
		return InterfaceBuilder<ClockFn, true>(settings);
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
		return true;
	}
};


}
