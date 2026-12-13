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


	constexpr InterfaceSettings GetSettings() const {
		return settings;
	}


	// Calls Require for each part that is missing. The interface calls it in a constant expression, so a missing part fails the build.
	constexpr bool Check() const {
		Require<"TcpIp: Clock<&fn>() is missing: the interface reads its time from it, for example .Clock<&NowMs>()">(ClockFn != nullptr);
		return true;
	}
};


}
