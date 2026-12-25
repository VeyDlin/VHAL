#pragma once
// The builder of the MQTT broker, in the ClientBuilder style: every method returns a modified copy, and the broker takes the whole chain as
// one constant expression, as in Mqtt::Broker<+[] { return Mqtt::BrokerBuilder()...; }>. The listener and the clock are required. The other
// settings have defaults. A missing required part fails the build with a Require message that starts with "MQTT: " (Utilities/CompileTime/
// Require.h), and so does a value that the protocol does not allow.
//
// The listener changes the type of the builder, because the broker's connection type is a template argument. The clock is a function
// pointer, which is a template argument too, so the broker's time source is known at compile time. The numbers are kept in BrokerSettings.
//
// The retained store changes the type of the builder in the same way (Retained<Store>()). Without it the store is NoRetainedStore, an empty class,
// and the broker keeps no retained messages. The store is held by value, and the broker builds it with no argument, so a user's store reaches
// its storage through a static object. A store that must be given its storage at run time needs a constructor argument, and this form cannot
// hold it: the broker would need a reference form, which is not built.
//
// The authenticator and the authorizer change the type of the builder in the same way (Authenticator<T>() and Authorizer<T>()). Without them the
// policies are NoAuthenticator and NoAuthorizer, which are empty classes: every CONNECT is accepted and every PUBLISH and SUBSCRIBE is allowed, and
// the broker never calls the policies. The policies are held by value, as the store is.
//
// The session store changes the type of the builder in the same way (SessionStore<Store>()). Without it the store is NoBrokerSessionStore, an empty
// class, and the broker keeps no session. With a store that keeps sessions, the broker resumes the sessions of its Clean Session 0 clients (Broker.h).
//
// A later module is added the same way: one flag in BrokerSettings or one type, one
// builder method here that sets it, and an if constexpr in the broker that reads it. A module that is not chosen is not built in.
#include <Protocols/Network/MillisecondClock.h>
#include <Protocols/Network/Mqtt/BrokerAuthentication.h>
#include <Protocols/Network/Mqtt/BrokerSessionStore.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Listener.h>
#include <Protocols/Network/Mqtt/NoBrokerSessionStore.h>
#include <Protocols/Network/Mqtt/RetainedStore.h>
#include <Utilities/CompileTime/Require.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <type_traits>


namespace Mqtt {


// The shortest Client Identifier that a server MUST allow: 1 to 23 UTF-8 encoded bytes (MQTT 3.1.1 section 3.1.3.1, MQTT-3.1.3-5). A server
// MAY allow a longer one, but not a shorter one, so MaxClientIdentifierLength is not below this value.
inline constexpr std::size_t MinimumClientIdentifierLength = 23U;


// The largest Packet Identifier (MQTT 3.1.1 section 2.3.1). The identifiers of the QoS 1 module run from 1 to this value and wrap to 1, so an
// in-flight window of up to this many messages always has a free identifier when it has room.
inline constexpr uint16 BrokerMaximumPacketIdentifier = 65535U;


// The numbers that the broker is built with. Each one is read by the broker at compile time, and none of them is a run-time variable.
struct BrokerSettings {
	// The number of clients the broker serves at once. Each one takes a slot, with its connection and its receive buffer. Default 4, at least 1.
	std::size_t maxClients = 4U;

	// The size of the receive buffer of each slot, and of the one send buffer that the broker shares, in bytes. A packet larger than it is
	// refused (PacketReceiver). Default 256, not below the smallest CONNECT packet (14 bytes).
	std::size_t maxPacketSize = 256U;

	// The time one write may take, in milliseconds. A write that fails or times out closes that client's connection. Default 1000.
	uint32 writeTimeoutMs = 1000U;

	// The time a new connection has to send its CONNECT packet, in milliseconds. MQTT 3.1.1 section 3.1.4, step 1: the server SHOULD close a
	// connection that has not sent CONNECT within a reasonable amount of time. The spec gives no number, so this one is a default. Default 10000.
	uint32 connectTimeoutMs = 10000U;

	// The longest Client Identifier that the broker accepts, in bytes. The slot stores it, so it is fixed at compile time. Default 23, the
	// minimum that the spec requires (section 3.1.3.1).
	std::size_t maxClientIdentifierLength = MinimumClientIdentifierLength;

	// The longest the broker waits in one call of its listener or of a connection when a pass of Poll handled nothing, in milliseconds. It
	// keeps an idle broker from spinning (see Broker::Poll). Default 10.
	uint32 idleWaitMs = 10U;

	// The number of subscriptions that the broker holds, for all its clients together (BrokerSubscriptions.h). 0 builds no pool, and every
	// SUBSCRIBE filter is refused. Default 16.
	std::size_t subscriptionCount = 16U;

	// The longest Topic Filter that a subscription takes, in bytes. Each entry stores this many bytes for its filter. Default 64.
	std::size_t subscriptionMaxFilterLength = 64U;

	// The most entries that one client may hold in the pool, as set by Subscriptions(). 0 is no cap, and then the broker is the same as before the cap (Broker.h).
	std::size_t subscriptionPerClient = 0U;

	// Whether GuaranteeRestore() is set. Its check runs at the build, so nothing is checked without it.
	bool subscriptionGuaranteeRestore = false;

	// Whether the will module is on. Will() sets it. Off by default, and then a will in a CONNECT is parsed and ignored (Broker.h).
	bool willEnabled = false;

	// The longest will topic and the largest will payload that a slot stores, in bytes, when the will module is on. Default 64 and 128.
	std::size_t maxWillTopicLength = 64U;
	std::size_t maxWillPayloadBytes = 128U;

	// The highest QoS that the broker grants to a subscription and sends a message at (MQTT 3.1.1 sections 3.8.4 and 3.3.5). AtMostOnce, the
	// default, turns the QoS 1 and QoS 2 modules off, so every grant is QoS 0. AtLeastOnce turns the QoS 1 module on. ExactlyOnce turns on
	// the QoS 1 module and the QoS 2 module.
	QualityOfService highestQualityOfService = QualityOfService::AtMostOnce;

	// The number of messages at QoS 1 and QoS 2 that are in flight to one client at once, its outbound window, and the number of QoS 2 identifiers
	// that one client may have waiting for PUBREL, its inbound table. A message for a client whose window is full is not sent to it (see Broker.h).
	// Used only when the QoS 1 module is on, and the inbound table only with the QoS 2 module. Default 4, from 1 to 65535.
	std::size_t inFlightPerClient = 4U;

	// Whether the session expiry is on. SessionExpiry() sets it. Off by default, and then no session is ever discarded for being idle (Broker.h).
	bool sessionExpiryEnabled = false;

	// The time a disconnected session may be idle before it is discarded, in milliseconds. It is read only when sessionExpiryEnabled is set.
	uint32 sessionExpiryMs = 0U;
};


// True when the store is one that keeps the last-seen time of its sessions as well: the store keeps sessions (keepsSession) and it keeps their times
// (keepsLastSeen, BrokerSessionStore.h, rule 18). A store that does not keep sessions has no keepsLastSeen, and the check is false for it.
template <typename Store>
concept KeepsSessionTimes = Store::keepsSession && Store::keepsLastSeen;


// The builder itself. ListenerKind is void until Listener<T>() is called, ClockFn is nullptr until Clock<Fn>() is called, RetainedKind is
// NoRetainedStore until Retained<Store>() is called, and AuthenticatorKind and AuthorizerKind are NoAuthenticator and NoAuthorizer until
// Authenticator<T>() and Authorizer<T>() are called. SessionStoreKind is NoBrokerSessionStore until SessionStore<Store>() is called. Each method returns
// the builder with one part changed, so a chain of calls is built at compile time and nothing is stored at run time.
template <typename ListenerKind = void, uint32 (*ClockFn)() = nullptr, typename RetainedKind = NoRetainedStore,
	typename AuthenticatorKind = NoAuthenticator, typename AuthorizerKind = NoAuthorizer, typename SessionStoreKind = NoBrokerSessionStore>
class BrokerBuilder {
public:
	// The listener type that the broker accepts its connections from. void until Listener<T>() is called.
	using ListenerType = ListenerKind;

	// The store type of the retained messages. NoRetainedStore until Retained<Store>() is called.
	using RetainedStoreType = RetainedKind;

	// The policy types. NoAuthenticator and NoAuthorizer until Authenticator<T>() and Authorizer<T>() are called.
	using AuthenticatorType = AuthenticatorKind;
	using AuthorizerType = AuthorizerKind;

	// The store type of the sessions. NoBrokerSessionStore until SessionStore<Store>() is called.
	using SessionStoreType = SessionStoreKind;

	// The clock that the broker reads its time from, in milliseconds. nullptr until Clock<Fn>() is called.
	static constexpr uint32 (*clockFunction)() = ClockFn;


private:
	BrokerSettings settings{};


public:
	constexpr BrokerBuilder() = default;


	explicit constexpr BrokerBuilder(const BrokerSettings& given) : settings(given) {
	}


	// The listener class. Mqtt::Listener (Listener.h) names the members it needs: ConnectionType, Accept and Close, with the signatures of
	// that file. A type that does not have them is refused here with the message below.
	template <typename Type>
	constexpr BrokerBuilder<Type, ClockFn, RetainedKind, AuthenticatorKind, AuthorizerKind, SessionStoreKind> Listener() const {
		Require<"MQTT: Listener<T>() needs a type that satisfies Mqtt::Listener: ConnectionType, Accept(timeoutMs) and Close() with the signatures of Listener.h">(
			Mqtt::Listener<Type>);
		return BrokerBuilder<Type, ClockFn, RetainedKind, AuthenticatorKind, AuthorizerKind, SessionStoreKind>(settings);
	}


	// The clock: a function that returns milliseconds as uint32 or uint64, for example System::GetMs. Required. A uint64 clock is cut to its
	// low 32 bits (Protocols/Network/MillisecondClock.h); the broker takes wrap-safe differences of its values (Ticks.h).
	template <auto (*Fn)()>
	constexpr BrokerBuilder<ListenerKind, MillisecondClock<Fn>(), RetainedKind, AuthenticatorKind, AuthorizerKind, SessionStoreKind> Clock() const {
		return BrokerBuilder<ListenerKind, MillisecondClock<Fn>(), RetainedKind, AuthenticatorKind, AuthorizerKind, SessionStoreKind>(settings);
	}


	// The retained messages (MQTT 3.1.1 section 3.3.1.3): the broker keeps them in Store, which is held by value. The type must satisfy
	// Mqtt::RetainedStore (RetainedStore.h), and MemoryRetainedStore.h is the RAM store. Without this call the module is off.
	template <typename Store>
	constexpr BrokerBuilder<ListenerKind, ClockFn, Store, AuthenticatorKind, AuthorizerKind, SessionStoreKind> Retained() const {
		Require<"MQTT: Retained<T>() needs a type that satisfies Mqtt::RetainedStore: Store, GetCount, Get and Clear with the signatures of RetainedStore.h">(
			Mqtt::RetainedStore<Store>);
		return BrokerBuilder<ListenerKind, ClockFn, Store, AuthenticatorKind, AuthorizerKind, SessionStoreKind>(settings);
	}


	// The authenticator (MQTT 3.1.1 section 3.1.4, step 3): the broker holds it by value, and it checks each CONNECT before the takeover. The type must
	// satisfy Mqtt::Authenticator (BrokerAuthentication.h). Without this call every CONNECT is accepted.
	template <typename Type>
	constexpr BrokerBuilder<ListenerKind, ClockFn, RetainedKind, Type, AuthorizerKind, SessionStoreKind> Authenticator() const {
		Require<"MQTT: Authenticator<T>() needs a type that satisfies Mqtt::Authenticator: Authenticate with the signature of BrokerAuthentication.h">(
			Mqtt::Authenticator<Type>);
		return BrokerBuilder<ListenerKind, ClockFn, RetainedKind, Type, AuthorizerKind, SessionStoreKind>(settings);
	}


	// The authorizer (MQTT 3.1.1 sections 3.3.5, 3.9.3 and 5.4.2): the broker holds it by value, and it checks each client's PUBLISH, SUBSCRIBE filter
	// and will. The type must satisfy Mqtt::Authorizer (BrokerAuthentication.h). Without this call every PUBLISH and SUBSCRIBE is allowed.
	template <typename Type>
	constexpr BrokerBuilder<ListenerKind, ClockFn, RetainedKind, AuthenticatorKind, Type, SessionStoreKind> Authorizer() const {
		Require<"MQTT: Authorizer<T>() needs a type that satisfies Mqtt::Authorizer: MayPublish and MaySubscribe with the signatures of BrokerAuthentication.h">(
			Mqtt::Authorizer<Type>);
		return BrokerBuilder<ListenerKind, ClockFn, RetainedKind, AuthenticatorKind, Type, SessionStoreKind>(settings);
	}


	// The sessions of the Clean Session 0 clients (MQTT 3.1.1 sections 3.1.2.4 and 4.1): the broker keeps them in Store, which is held by value. The type
	// must satisfy Mqtt::BrokerSessionStore (BrokerSessionStore.h), and MemoryBrokerSessionStore.h is the RAM store. Without this call the broker keeps no
	// session, which is NoBrokerSessionStore.
	template <typename Store>
	constexpr BrokerBuilder<ListenerKind, ClockFn, RetainedKind, AuthenticatorKind, AuthorizerKind, Store> SessionStore() const {
		Require<"MQTT: SessionStore<T>() needs a type that satisfies Mqtt::BrokerSessionStore: keepsSession, and with it Find, Create, Discard, AddSubscription, RemoveSubscription, ForEachSubscription, HoldInbound, ReleaseInbound, IsInboundHeld and ForEachInbound of BrokerSessionStore.h">(
			Mqtt::BrokerSessionStore<Store>);
		Require<"MQTT: SessionExpiry() is set, and this store cannot expire its sessions: SessionStore<T>() needs a store with keepsLastSeen true (BrokerSessionStore.h, rule 18)">(
			!settings.sessionExpiryEnabled || Mqtt::KeepsSessionTimes<Store>);
		return BrokerBuilder<ListenerKind, ClockFn, RetainedKind, AuthenticatorKind, AuthorizerKind, Store>(settings);
	}


	// The session expiry (MQTT 3.1.1 section 3.1.2.4, and Sessions in Broker.h): a session of a Clean Session 0 client that is offline and idle for
	// disconnectedMs is discarded. It is off by default. It needs a store that keeps the last-seen times (KeepsSessionTimes), so it is refused with
	// the empty store and with a store that keeps no times, and it is refused with 0, which would expire every session at once. It comes after
	// SessionStore<T>(), since the store it checks is the one given by then. A SessionStore<T>() after it is checked too, so a later store without the
	// times is refused as well.
	constexpr BrokerBuilder SessionExpiry(uint32 disconnectedMs) const {
		Require<"MQTT: SessionExpiry() needs a store that keeps sessions and their last-seen times: SessionStore<T>() with a store that has keepsSession and keepsLastSeen true (BrokerSessionStore.h)">(
			Mqtt::KeepsSessionTimes<SessionStoreKind>);
		Require<"MQTT: SessionExpiry() needs a disconnectedMs above 0: a session that expires at once is not kept">(disconnectedMs >= 1U);
		BrokerBuilder next = *this;
		next.settings.sessionExpiryEnabled = true;
		next.settings.sessionExpiryMs = disconnectedMs;
		return next;
	}


	// The number of clients the broker serves at once. Default 4, at least 1.
	constexpr BrokerBuilder MaxClients(std::size_t count) const {
		Require<"MQTT: MaxClients() is below 1: a broker serves at least one client">(count >= 1U);
		BrokerBuilder next = *this;
		next.settings.maxClients = count;
		return next;
	}


	// The size of the receive buffer of each slot, and of the shared send buffer. Default 256. It must hold the smallest CONNECT packet:
	// a fixed header of two bytes, the ten bytes of the variable header, and the two bytes of an empty Client Identifier, 14 bytes in all.
	constexpr BrokerBuilder MaxPacketSize(std::size_t bytes) const {
		Require<"MQTT: MaxPacketSize() is below the smallest CONNECT packet, which is 14 bytes">(bytes >= 2U + ConnectVariableHeaderLength + 2U);
		BrokerBuilder next = *this;
		next.settings.maxPacketSize = bytes;
		return next;
	}


	// The time one write may take, in milliseconds. Default 1000.
	constexpr BrokerBuilder WriteTimeout(uint32 ms) const {
		BrokerBuilder next = *this;
		next.settings.writeTimeoutMs = ms;
		return next;
	}


	// The time a new connection has to send its CONNECT, in milliseconds. Default 10000.
	constexpr BrokerBuilder ConnectTimeout(uint32 ms) const {
		BrokerBuilder next = *this;
		next.settings.connectTimeoutMs = ms;
		return next;
	}


	// The longest Client Identifier the broker accepts, in bytes. Default 23. The spec requires a server to allow 23 bytes (MQTT 3.1.1
	// section 3.1.3.1, MQTT-3.1.3-5), so a smaller value is refused here.
	constexpr BrokerBuilder MaxClientIdentifierLength(std::size_t bytes) const {
		Require<"MQTT: MaxClientIdentifierLength() is below 23, the shortest Client Identifier that a server MUST allow (MQTT 3.1.1 section 3.1.3.1)">(
			bytes >= MinimumClientIdentifierLength);
		BrokerBuilder next = *this;
		next.settings.maxClientIdentifierLength = bytes;
		return next;
	}


	// The longest wait of an idle pass of Poll, in milliseconds. Default 10. 0 makes an idle pass return at once.
	constexpr BrokerBuilder IdleWait(uint32 ms) const {
		BrokerBuilder next = *this;
		next.settings.idleWaitMs = ms;
		return next;
	}


	// The subscriptions of all the clients together: count entries, each with room for a Topic Filter of maxFilterLength bytes. Default 16
	// entries of 64 bytes. A count of 0 builds no pool, so the broker takes no RAM for subscriptions and refuses every SUBSCRIBE filter.
	// perClient is the most entries that one client may hold (MQTT 3.1.1 sections 3.8.4 and 3.9.3, Broker.h). 0, the default, is no cap, and a
	// cap above 0 must not be above count, since a client that could hold more than the pool has would not be bounded by it.
	constexpr BrokerBuilder Subscriptions(std::size_t count, std::size_t maxFilterLength = 64U, std::size_t perClient = 0U) const {
		Require<"MQTT: Subscriptions() needs a maxFilterLength from 1 to 65535 bytes, the longest UTF-8 string of the protocol">(
			maxFilterLength >= 1U && maxFilterLength <= static_cast<std::size_t>(MaxStringBytes));
		Require<"MQTT: Subscriptions() needs a perClient that is not above count, the size of the pool">(perClient <= count);
		BrokerBuilder next = *this;
		next.settings.subscriptionCount = count;
		next.settings.subscriptionMaxFilterLength = maxFilterLength;
		next.settings.subscriptionPerClient = perClient;
		return next;
	}


	// The guarantee that a restore and a SUBSCRIBE within the cap find a free entry (MQTT 3.1.1 sections 3.8.4, 3.9.3 and 3.2.2.2, and Sessions in Broker.h).
	// It is opt-in, and it is checked when the broker is built (CheckSubscriptionGuarantee). With maxClients times perClient at most count, each slot holds at
	// most perClient entries, and only the slots that are connected or in their CONNECT hold entries, so the other slots hold at most (maxClients - 1) times
	// perClient, and a slot that is free within the cap has perClient entries of the pool free. Without the guarantee, nothing is checked.
	constexpr BrokerBuilder GuaranteeRestore() const {
		BrokerBuilder next = *this;
		next.settings.subscriptionGuaranteeRestore = true;
		return next;
	}


	// Calls Require when GuaranteeRestore() is set and the cap does not hold: there must be a cap, and maxClients times perClient must not be above count.
	// The division is exact for the integers of the check, and it cannot overflow. The broker calls it, so a build that breaks the guarantee does not compile.
	constexpr bool CheckSubscriptionGuarantee() const {
		if (!settings.subscriptionGuaranteeRestore) {
			return true;
		}

		Require<"MQTT: GuaranteeRestore() needs a per-client cap: Subscriptions(count, maxFilterLength, perClient) with perClient above 0">(
			settings.subscriptionPerClient > 0U);
		Require<"MQTT: GuaranteeRestore() is refused: maxClients times perClient is above the pool count, so a restore may not fit (MaxClients, Subscriptions)">(
			settings.subscriptionPerClient <= settings.subscriptionCount / settings.maxClients);
		return true;
	}


	// The will messages (MQTT 3.1.1 section 3.1.2.5). Each slot then stores one will: a topic of up to maxTopicLength bytes, a payload of up to
	// maxPayloadBytes bytes, its QoS and its retain flag. A CONNECT whose will does not fit gets CONNACK 0x03 (Broker.h). A topic length of 0 is
	// refused, since a Topic Name has at least one character (MQTT-4.7.3-1). A payload length of 0 is allowed, since a will may be empty.
	constexpr BrokerBuilder Will(std::size_t maxTopicLength = 64U, std::size_t maxPayloadBytes = 128U) const {
		Require<"MQTT: Will() needs a maxTopicLength of at least 1 byte, since a Topic Name has at least one character (MQTT-4.7.3-1)">(
			maxTopicLength >= 1U);
		BrokerBuilder next = *this;
		next.settings.willEnabled = true;
		next.settings.maxWillTopicLength = maxTopicLength;
		next.settings.maxWillPayloadBytes = maxPayloadBytes;
		return next;
	}


	// The QoS 1 and QoS 2 modules (MQTT 3.1.1 sections 3.8.4, 3.3.5, 4.3.2 and 4.3.3). The highest QoS is the most a subscription is granted, and the most
	// a message is sent at (the application's Publish is capped by it). AtMostOnce, the default, builds neither module. AtLeastOnce builds the QoS 1
	// module, and ExactlyOnce builds the QoS 1 module and the QoS 2 module too. inFlightPerClient is the outbound window of each client, and the
	// inbound table of QoS 2 identifiers has the same size. The window must be from 1 to 65535, since a window of 0 sends nothing and a window above
	// the identifiers has no free one.
	constexpr BrokerBuilder QualityOfService(Mqtt::QualityOfService highest, std::size_t inFlightPerClient = 4U) const {
		Require<"MQTT: QualityOfService() needs a QoS of 0, 1 or 2">(
			static_cast<uint8>(highest) <= static_cast<uint8>(Mqtt::QualityOfService::ExactlyOnce));
		Require<"MQTT: QualityOfService() needs an inFlightPerClient from 1 to 65535 messages">(
			inFlightPerClient >= 1U && inFlightPerClient <= static_cast<std::size_t>(BrokerMaximumPacketIdentifier));
		BrokerBuilder next = *this;
		next.settings.highestQualityOfService = highest;
		next.settings.inFlightPerClient = inFlightPerClient;
		return next;
	}


	constexpr BrokerSettings GetSettings() const {
		return settings;
	}


	// Calls Require for each required part that is missing. The broker calls it in a constant expression, so a missing part fails the build.
	static constexpr bool Check() {
		Require<"MQTT: Listener<T>() is missing: give the listener class, for example .Listener<Mqtt::SocketListener<>>()">(
			!std::is_void_v<ListenerKind>);
		Require<"MQTT: Clock<&fn>() is missing: the broker reads its time from it, for example .Clock<&NowMs>()">(ClockFn != nullptr);
		Require<"MQTT: Authorizer<TopicPrefixAuthorizer>() needs an authenticator that binds the Client Identifier, such as Authenticator<StaticCredentials<...>>(), since the prefix is the identifier the client chose (BrokerAuthentication.h)">(
			!std::is_same_v<AuthorizerKind, TopicPrefixAuthorizer> || !std::is_same_v<AuthenticatorKind, NoAuthenticator>);
		return true;
	}
};


}
