#pragma once
// The builder of the MQTT client, in the VUB style: every method returns a modified copy, and the client takes the whole chain as one
// constant expression, as in VUB::Stack<+[] { return VUB::Builder()...; }>. The transport and the clock are required. The other settings
// have defaults. A missing required part fails the build with a Require message that starts with "MQTT: " (Utilities/CompileTime/Require.h),
// and so does a value that the protocol does not allow.
//
// The transport changes the type of the builder, because the client's connection type is a template argument. The clock is a function
// pointer, which is a template argument too, so the client's time source is known at compile time. The numbers are kept in ClientSettings.
//
// A later module (QoS 1, a will, session resume, MQTT 5.0) is added the same way: one flag in ClientSettings, one builder method here
// that sets it, and an if constexpr in the client that reads it. A module that is not chosen is not built into the client.
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <type_traits>


namespace Mqtt {


// The smallest CONNECT packet (MQTT 3.1.1 section 3.1): a fixed header of two bytes (the type, and a Remaining Length of 12 in one byte),
// then the variable header of ten bytes, then an empty client identifier with its two bytes of length. MaxPacketSize is not below it.
inline constexpr std::size_t MinimumConnectPacketSize = 2U + ConnectVariableHeaderLength + 2U;


// The numbers that the client is built with. A module that a later part adds is a flag here, set by its builder method, and read by the
// client with if constexpr.
struct ClientSettings {
	// The size of the receive buffer and of the send buffer, each, in bytes. The receiver refuses a packet larger than it (PacketReceiver).
	// The send buffer holds a packet's fixed and variable header; a payload is written from the caller's span, so it may be larger.
	std::size_t maxPacketSize = 256U;

	// The time one write may take, in milliseconds. The client closes the connection when a write fails or times out.
	uint32 writeTimeoutMs = 1000U;

	// The number of subscriptions the client can hold (Subscriptions() in the builder). 0 builds no subscription table.
	std::size_t subscriptionCount = 0U;

	// The largest Topic Filter that a subscription takes, in bytes. Each slot stores this many bytes for its filter.
	std::size_t subscriptionMaxFilterLength = 64U;
};


// The builder itself. TransportKind is void until Transport<T>() is called, and ClockFn is nullptr until Clock<Fn>() is called. Each
// method returns the builder with one part changed, so a chain of calls is built at compile time and nothing is stored at run time.
template <typename TransportKind = void, uint32 (*ClockFn)() = nullptr>
class ClientBuilder {
public:
	// The transport type that the client drives. void until Transport<T>() is called.
	using TransportType = TransportKind;

	// The clock that the client reads its time from, in milliseconds. nullptr until Clock<Fn>() is called.
	static constexpr uint32 (*clockFunction)() = ClockFn;


private:
	ClientSettings settings{};


public:
	constexpr ClientBuilder() = default;


	explicit constexpr ClientBuilder(const ClientSettings& given) : settings(given) {
	}


	// The transport class. Mqtt::Transport (Transport.h) names the members it needs: Open, Close, IsOpen, Write and Read. A type that does
	// not have them is refused here with the message below.
	template <typename Type>
	constexpr ClientBuilder<Type, ClockFn> Transport() const {
		Require<"MQTT: Transport<T>() needs a type that satisfies Mqtt::Transport: Open, Close, IsOpen, Write and Read with the signatures of Transport.h">(
			Mqtt::Transport<Type>);
		return ClientBuilder<Type, ClockFn>(settings);
	}


	// The size of the receive buffer and of the send buffer, each. Default 256. It must hold the smallest CONNECT packet.
	constexpr ClientBuilder MaxPacketSize(std::size_t bytes) const {
		Require<"MQTT: MaxPacketSize() is below the smallest CONNECT packet, which is 14 bytes">(bytes >= MinimumConnectPacketSize);
		ClientBuilder next = *this;
		next.settings.maxPacketSize = bytes;
		return next;
	}


	// The time one write may take, in milliseconds. Default 1000.
	constexpr ClientBuilder WriteTimeout(uint32 ms) const {
		ClientBuilder next = *this;
		next.settings.writeTimeoutMs = ms;
		return next;
	}


	// The subscription table: room for count subscriptions, and a filter of at most maxFilterLength bytes in each. The default count of 0
	// builds no table, and then Subscribe and Unsubscribe do not compile. maxFilterLength is from 1 to 65535 bytes, the longest UTF-8
	// string that the protocol allows (MQTT 3.1.1 section 1.5.3).
	constexpr ClientBuilder Subscriptions(std::size_t count, std::size_t maxFilterLength = 64U) const {
		Require<"MQTT: Subscriptions() needs a maxFilterLength from 1 to 65535 bytes, the longest UTF-8 string of the protocol">(
			maxFilterLength >= 1U && maxFilterLength <= static_cast<std::size_t>(MaxStringBytes));
		ClientBuilder next = *this;
		next.settings.subscriptionCount = count;
		next.settings.subscriptionMaxFilterLength = maxFilterLength;
		return next;
	}


	// The clock: a function that returns milliseconds as uint32. The client takes wrap-safe differences of its values (Ticks.h). Required.
	template <uint32 (*Fn)()>
	constexpr ClientBuilder<TransportKind, Fn> Clock() const {
		return ClientBuilder<TransportKind, Fn>(settings);
	}


	constexpr ClientSettings GetSettings() const {
		return settings;
	}


	// Calls Require for each required part that is missing. The client calls it in a constant expression, so a missing part fails the build.
	static constexpr bool Check() {
		Require<"MQTT: Transport<T>() is missing: give the transport class, for example .Transport<Mqtt::SocketTransport<>>()">(
			!std::is_void_v<TransportKind>);
		Require<"MQTT: Clock<&fn>() is missing: the client reads its time from it, for example .Clock<&NowMs>()">(ClockFn != nullptr);
		return true;
	}
};


}
