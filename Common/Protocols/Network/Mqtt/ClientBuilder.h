#pragma once
// The builder of the MQTT client, in the VUB style: every method returns a modified copy, and the client takes the whole chain as one
// constant expression, as in Vub::Stack<+[] { return Vub::Builder()...; }>. The transport and the clock are required. The other settings
// have defaults. A missing required part fails the build with a Require message that starts with "MQTT: " (Utilities/CompileTime/Require.h),
// and so does a value that the protocol does not allow.
//
// The transport changes the type of the builder, because the client's connection type is a template argument. The clock is a function
// pointer, which is a template argument too, so the client's time source is known at compile time. The numbers are kept in ClientSettings.
//
// A later module (the QoS 1 module is one, a will, MQTT 5.0) is added the same way: one flag in ClientSettings, one builder method here
// that sets it, and an if constexpr in the client that reads it. A module that is not chosen is not built into the client.
#include <Protocols/Network/MillisecondClock.h>
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <type_traits>


namespace Mqtt {


// The smallest CONNECT packet (MQTT 3.1.1 section 3.1): a fixed header of two bytes (the type, and a Remaining Length of 12 in one byte),
// then the variable header of ten bytes, then an empty client identifier with its two bytes of length. MaxPacketSize is not below it.
inline constexpr std::size_t MinimumConnectPacketSize = 2U + ConnectVariableHeaderLength + 2U;

// The largest in-flight table of the QoS 1 module. The Packet Identifiers run from 1 to 65535 (MQTT 3.1.1 section 2.3.1), and one of them is
// left free for a SUBSCRIBE or an UNSUBSCRIBE while the table is full.
inline constexpr std::size_t MaximumInFlightEntries = 65534U;

// The largest number of Topic Aliases in one direction (MQTT 5.0 section 3.1.2.11.5): the Topic Alias Maximum is a Two Byte Integer.
inline constexpr std::size_t MaximumTopicAliasCount = 65535U;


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

	// The highest quality of service that the client builds (QualityOfService). AtMostOnce builds no QoS 1 or QoS 2 code.
	QualityOfService highestQuality = QualityOfService::AtMostOnce;

	// The number of entries of the outbound table of the QoS 1 and QoS 2 modules, and of the inbound table of QoS 2, and 0 when the QoS 1
	// module is off.
	std::size_t inFlightCount = 0U;

	// True when the reconnect module is built (Reconnect()). Off by default, and then the client keeps none of the reconnect state.
	bool reconnect = false;

	// The first delay of the reconnect backoff and the largest one, in milliseconds. They are read only when reconnect is set.
	uint32 reconnectInitialDelayMs = 1000U;
	uint32 reconnectMaximumDelayMs = 60000U;

	// The MQTT version that the client speaks, set by Version5(). MQTT 3.1.1 by default. The 5.0 code of the client is built only for Version5.
	ProtocolVersion protocolVersion = ProtocolVersion::Version311;

	// The size, in bytes, of the buffer that keeps the Client Identifier which the server assigns (MQTT 5.0 section 3.2.2.3.7). It is used under 5.0 only.
	std::size_t assignedIdentifierLength = 64U;

	// The Topic Alias tables of MQTT 5.0 (TopicAliases() in the builder). The inbound count is the number of the server's aliases that the client
	// accepts, and it is sent as Topic Alias Maximum. The outbound count is the number of aliases the client may send. Both are 0 when the tables
	// are not built, and maxTopicLength is the longest topic that a table entry keeps, in bytes.
	uint16 topicAliasInbound = 0U;
	uint16 topicAliasOutbound = 0U;
	std::size_t topicAliasMaxTopicLength = 64U;
};


// The builder itself. TransportKind is void until Transport<T>() is called, and ClockFn is nullptr until Clock<Fn>() is called. SessionStoreKind is
// void until SessionStore<Store>() is called, and then the client uses that store, and otherwise the client uses ConnectionSessionStore. Each
// method returns the builder with one part changed, so a chain of calls is built at compile time and nothing is stored at run time.
template <typename TransportKind = void, uint32 (*ClockFn)() = nullptr, typename SessionStoreKind = void>
class ClientBuilder {
public:
	// The transport type that the client drives. void until Transport<T>() is called.
	using TransportType = TransportKind;

	// The clock that the client reads its time from, in milliseconds. nullptr until Clock<Fn>() is called.
	static constexpr uint32 (*clockFunction)() = ClockFn;

	// The store type that SessionStore<Store>() gave, or void. A void store is the default, which the client sizes from the QualityOfService.
	using SessionStoreType = SessionStoreKind;


private:
	ClientSettings settings{};


public:
	constexpr ClientBuilder() = default;


	explicit constexpr ClientBuilder(const ClientSettings& given) : settings(given) {
	}


	// The transport class. Mqtt::Transport (Transport.h) names the members it needs: Open, Close, IsOpen, Write and Read. A type that does
	// not have them is refused here with the message below.
	template <typename Type>
	constexpr ClientBuilder<Type, ClockFn, SessionStoreKind> Transport() const {
		Require<"MQTT: Transport<T>() needs a type that satisfies Mqtt::Transport: Open, Close, IsOpen, Write and Read with the signatures of Transport.h">(
			Mqtt::Transport<Type>);
		return ClientBuilder<Type, ClockFn, SessionStoreKind>(settings);
	}


	// The session store class: the state of the QoS 1 and QoS 2 messages is kept through it (ClientSessionStore.h). A type that does not have the
	// members of the concept is refused here. With a store of its own, the inFlight argument of QualityOfService() is ignored, and the store's own
	// capacity rules apply. A store of its own is used only by the QoS 1 and QoS 2 modules, so the highest quality must be above AtMostOnce, and
	// Check refuses the build otherwise. Without this call the client uses ConnectionSessionStore, which lives for one connection.
	template <typename Store>
	constexpr ClientBuilder<TransportKind, ClockFn, Store> SessionStore() const {
		Require<"MQTT: SessionStore<T>() needs a type that satisfies Mqtt::ClientSessionStore: the members of ClientSessionStore.h, with their signatures">(
			Mqtt::ClientSessionStore<Store>);
		return ClientBuilder<TransportKind, ClockFn, Store>(settings);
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


	// The QoS 1 and QoS 2 modules (MQTT 3.1.1 sections 4.3.2 and 4.3.3). The highest quality is the one the client builds. AtMostOnce, the
	// default, builds no QoS 1 or QoS 2 code and no table, and the modules cost nothing. AtLeastOnce builds the QoS 1 code and an outbound table
	// of inFlight Packet Identifiers, from 1 to MaximumInFlightEntries. ExactlyOnce builds the QoS 2 code too, and an inbound table of inFlight
	// Packet Identifiers: the QoS 2 PUBLISH packets of the server that wait for their PUBREL. The outbound table holds both QoS 1 and QoS 2
	// entries, so inFlight is the number of PUBLISH packets at QoS 1 or 2 that may wait for their acknowledgement at once. The inbound table
	// bounds the server's QoS 2 messages as well, since MQTT 3.1.1 has no receive maximum. The inFlight argument is ignored with AtMostOnce, and
	// also when the client has a session store of its own (SessionStore<Store>()), whose own capacity rules apply.
	constexpr ClientBuilder QualityOfService(Mqtt::QualityOfService highest, std::size_t inFlight = 4U) const {
		Require<"MQTT: QualityOfService(AtLeastOnce) needs an inFlight from 1 to 65534 entries">(
			highest != Mqtt::QualityOfService::AtLeastOnce || (inFlight >= 1U && inFlight <= MaximumInFlightEntries));
		Require<"MQTT: QualityOfService(ExactlyOnce) needs an inFlight from 1 to 65534 entries">(
			highest != Mqtt::QualityOfService::ExactlyOnce || (inFlight >= 1U && inFlight <= MaximumInFlightEntries));
		ClientBuilder next = *this;
		next.settings.highestQuality = highest;
		next.settings.inFlightCount = highest == Mqtt::QualityOfService::AtMostOnce ? 0U : inFlight;
		return next;
	}


	// The reconnect module. After a connection that Connect made is lost without a Disconnect, Poll connects again with the arguments of the last
	// Connect: the first attempt comes initialDelayMs after the loss, each failed attempt doubles the delay up to maximumDelayMs, and a successful
	// attempt resets it to initialDelayMs. The delays are exact, with no jitter: the builder has no random source, and the attempt times are part of
	// the contract that Poll gives. Off by default, and then the client keeps no copy of the arguments and no connection handler.
	constexpr ClientBuilder Reconnect(uint32 initialDelayMs = 1000U, uint32 maximumDelayMs = 60000U) const {
		Require<"MQTT: Reconnect() needs an initialDelayMs of at least 1 millisecond">(initialDelayMs >= 1U);
		Require<"MQTT: Reconnect() needs a maximumDelayMs that is not below initialDelayMs">(maximumDelayMs >= initialDelayMs);
		ClientBuilder next = *this;
		next.settings.reconnect = true;
		next.settings.reconnectInitialDelayMs = initialDelayMs;
		next.settings.reconnectMaximumDelayMs = maximumDelayMs;
		return next;
	}


	// The MQTT 5.0 client (MQTT 5.0 sections 3.1 to 3.14 and 4.1 to 4.13). The client speaks MQTT 5.0 on the wire, with the Version5 packets, and it
	// keeps the 5.0 members: the connect properties, the Will Properties, the server limits and the reason codes. Every 5.0 member and code path is
	// built only for this, and a client without it is the MQTT 3.1.1 client, unchanged. The module works with every other module, as the 3.1.1 client does.
	constexpr ClientBuilder Version5() const {
		ClientBuilder next = *this;
		next.settings.protocolVersion = ProtocolVersion::Version5;
		return next;
	}


	// The size of the buffer that keeps the Client Identifier which the server assigns in its CONNACK (MQTT 5.0 section 3.2.2.3.7). The identifier is
	// copied into it, and an identifier longer than the buffer fails Connect. Default 64. It is used under MQTT 5.0 only, and it costs nothing otherwise.
	constexpr ClientBuilder AssignedIdentifierLength(std::size_t bytes) const {
		Require<"MQTT: AssignedIdentifierLength() needs a length from 1 to 65535 bytes, the longest UTF-8 string of the protocol">(
			bytes >= 1U && bytes <= static_cast<std::size_t>(MaxStringBytes));
		ClientBuilder next = *this;
		next.settings.assignedIdentifierLength = bytes;
		return next;
	}


	// The Topic Alias tables of MQTT 5.0 (sections 3.3.2.3.4 and 3.1.2.11.5). The inbound count is the number of aliases that the server may send to
	// this client, from 0 to 65535, and it is sent as the Topic Alias Maximum of CONNECT. The outbound count is the number of aliases this client may
	// send, from 0 to 65535, and the server's Topic Alias Maximum caps it at run time. At least one count is above 0. maxTopicLength is the longest topic
	// a table entry keeps, from 1 to 65535 bytes: a longer topic is sent without an alias (outbound), and refused (inbound). Only Version5() may use
	// it, which Check() enforces, since the builder is order-free. The tables cost nothing in a client that does not build them.
	constexpr ClientBuilder TopicAliases(std::size_t inbound, std::size_t outbound, std::size_t maxTopicLength = 64U) const {
		Require<"MQTT: TopicAliases() needs an inbound count from 0 to 65535">(inbound <= MaximumTopicAliasCount);
		Require<"MQTT: TopicAliases() needs an outbound count from 0 to 65535">(outbound <= MaximumTopicAliasCount);
		Require<"MQTT: TopicAliases() needs at least one of the inbound and outbound counts above 0">(inbound > 0U || outbound > 0U);
		Require<"MQTT: TopicAliases() needs a maxTopicLength from 1 to 65535 bytes, the longest UTF-8 string of the protocol">(
			maxTopicLength >= 1U && maxTopicLength <= static_cast<std::size_t>(MaxStringBytes));
		ClientBuilder next = *this;
		next.settings.topicAliasInbound = static_cast<uint16>(inbound);
		next.settings.topicAliasOutbound = static_cast<uint16>(outbound);
		next.settings.topicAliasMaxTopicLength = maxTopicLength;
		return next;
	}


	// The clock: a function that returns milliseconds as uint32 or uint64, for example System::GetMs. Required. A uint64 clock is cut to its
	// low 32 bits (Protocols/Network/MillisecondClock.h); the client takes wrap-safe differences of its values (Ticks.h).
	template <auto (*Fn)()>
	constexpr ClientBuilder<TransportKind, MillisecondClock<Fn>(), SessionStoreKind> Clock() const {
		return ClientBuilder<TransportKind, MillisecondClock<Fn>(), SessionStoreKind>(settings);
	}


	constexpr ClientSettings GetSettings() const {
		return settings;
	}


	// Calls Require for each required part that is missing, and for a combination that the client does not use. The client calls it in a constant
	// expression, so a missing part fails the build.
	constexpr bool Check() const {
		Require<"MQTT: Transport<T>() is missing: give the transport class, for example .Transport<Mqtt::SocketTransport<>>()">(
			!std::is_void_v<TransportKind>);
		Require<"MQTT: Clock<&fn>() is missing: the client reads its time from it, for example .Clock<&NowMs>()">(ClockFn != nullptr);
		Require<"MQTT: SessionStore<T>() needs QualityOfService() above AtMostOnce: a session store of its own is used only by the QoS 1 and QoS 2 modules">(
			std::is_void_v<SessionStoreKind> || settings.highestQuality != Mqtt::QualityOfService::AtMostOnce);
		if constexpr (!std::is_void_v<SessionStoreKind>) {
			Require<"MQTT: Version5() needs a session store with AddOutboundWithProperties(entry, block): see Mqtt::ClientSessionStoreVersion5 in ClientSessionStore.h">(
				settings.protocolVersion != ProtocolVersion::Version5 || Mqtt::ClientSessionStoreVersion5<SessionStoreKind>);
		}

		Require<"MQTT: TopicAliases() needs Version5(): the topic aliases are an MQTT 5.0 feature">(
			(settings.topicAliasInbound == 0U && settings.topicAliasOutbound == 0U) || settings.protocolVersion == ProtocolVersion::Version5);
		return true;
	}
};


}
