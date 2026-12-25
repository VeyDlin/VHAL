#pragma once
// The MQTT client core, for MQTT 3.1.1 (sections 3.1, 3.2, 3.3, 3.12 to 3.14, and the rules of 4.1 to 4.4 and 4.8 that they use). It has
// CONNECT and CONNACK, PUBLISH at QoS 0, the keep-alive with PINGREQ and PINGRESP, DISCONNECT, and the subscriptions of SUBSCRIBE and
// UNSUBSCRIBE, each with its own handler. The subscriptions are built by Subscriptions() (ClientBuilder.h) and cost nothing when they are
// not chosen. QoS 1 is the module of QualityOfService(AtLeastOnce, inFlight): the PUBLISH at QoS 1 with its PUBACK, the subscriptions at
// QoS 1, the incoming QoS 1 messages, and Flush. With the module off it costs nothing. QoS 2 is the module of QualityOfService(ExactlyOnce,
// inFlight) (MQTT 3.1.1 section 4.3.3): the PUBLISH at QoS 2 with its PUBREC, PUBREL and PUBCOMP, the subscriptions at QoS 2, and the incoming
// QoS 2 messages. It is built on the QoS 1 module, and it costs nothing without it. The state of the QoS 1 and QoS 2 messages is kept through
// the session store of ClientSessionStore.h: ConnectionSessionStore by default, or the caller's own store (SessionStore<Store>()). A store that
// keeps the session (MemorySessionStore.h) keeps it across a close with Clean Session 0, and Connect resumes it (MQTT 3.1.1 sections 3.2.2.2 and
// 4.4). The will comes in a later part, with its own builder method.
//
// The reconnect module is the module of Reconnect(initialDelayMs, maximumDelayMs) (ClientBuilder.h). After a connection that Connect made is lost
// without a Disconnect, Poll connects again with the arguments of the last Connect (see Connect, Poll and SetConnectionHandler). The client then keeps
// a copy of the host, the port and the ConnectOptions, which are views: the caller keeps their strings alive while the client may reconnect. With the
// module off it keeps none of it, and it has no connection handler. A server with no session gets the subscriptions again (MQTT 3.1.1 section
// 3.2.2.2), and a server that resumed the session gets none, because it kept them.
//
// The MQTT 5.0 client is the choice of Version5() (ClientBuilder.h), made at compile time (MQTT 5.0 sections 3.1 to 3.14 and 4.1 to 4.13 for the
// parts it builds). A client built without it has none of this code: its packets are the 3.1.1 packets, and its size is pinned. With it, every
// packet that the client sends or reads is the Version5 packet of its kind, and the 3.1.1 branches are not compiled. The 5.0 members (the connect
// properties of ConnectOptions, the properties of the will, the server limits, the last Reason Code and the assigned Client Identifier buffer) are
// [[no_unique_address]] empty storage in a 3.1.1 client. The server's limits are enforced on what the client sends and on what it receives. A
// refusal in CONNACK is a Connect that fails with the status of its Reason Code, and a server DISCONNECT closes the connection with its reason kept.
// The PUBLISH properties, the properties of an incoming PUBLISH (with the subscription identifiers) and the SUBSCRIBE options are built, as the
// Version 5.0 section of the wiki describes. The topic aliases are the module of TopicAliases() (ClientBuilder.h), and the enhanced authentication
// is not built yet.
//
// The client is built by ClientBuilder, as Client<+[] { return Mqtt::ClientBuilder().Transport<T>().MaxPacketSize(512).Clock<&fn>(); }>.
// Its buffers are std::arrays sized from MaxPacketSize: nothing is allocated, and no exception is thrown. The client is not thread-safe:
// one task drives every call, as WebSocketClient is driven. It has no task of its own, so it runs with or without an RTOS. Time comes
// from the clock in the builder, and every time check is a wrap-safe difference (Utilities/Time/Ticks.h).
//
// The transport is the Mqtt::Transport concept of Transport.h. Every write uses the builder's WriteTimeout. A write that fails or times
// out, and a read error, closes the connection: a partly sent packet leaves the stream out of step, and the caller starts again with
// Connect. A protocol violation closes the connection too (MQTT 3.1.1 section 4.8, MQTT-4.8.0-1), and then Poll or Connect returns the
// error.
//
// The client refuses an inbound packet that the server must not send. These are the packets a client never receives (the direction
// column of MQTT 3.1.1 Table 2.1: CONNECT, SUBSCRIBE, UNSUBSCRIBE, PINGREQ and DISCONNECT are client to server), a second CONNACK, and an
// acknowledgement of a packet that this core has not sent (PUBACK unless the QoS 1 module is built and the identifier is in flight, and PUBREC
// and PUBCOMP unless the QoS 2 module is built and the identifier waits for it). A SUBACK or an UNSUBACK is accepted only while the Subscribe
// or Unsubscribe that sent its packet waits for it, and any other one is refused the same way. A PUBREL is a request, not an acknowledgement,
// so it is taken with the QoS 2 module and refused without it. The PUBLISH at QoS 2 is refused unless the QoS 2 module is built, and the one
// at QoS 1 when the QoS 1 module is off.
#include <Protocols/Network/Mqtt/ClientBuilder.h>
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/ConnectPacket.h>
#include <Protocols/Network/Mqtt/ConnectionSessionStore.h>
#include <Protocols/Network/Mqtt/Data.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/PacketReceiver.h>
#include <Protocols/Network/Mqtt/PublishPacket.h>
#include <Protocols/Network/Mqtt/SubscribePacket.h>
#include <Protocols/Network/Mqtt/SubscriptionTable.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Protocols/Network/Mqtt/Transport.h>
#include <Protocols/Network/Mqtt/Version5/ConnectPackets.h>
#include <Protocols/Network/Mqtt/Version5/PublishPackets.h>
#include <Protocols/Network/Mqtt/Version5/Properties.h>
#include <Protocols/Network/Mqtt/Version5/ReasonCode.h>
#include <Protocols/Network/Mqtt/Version5/SubscribePackets.h>
#include <System/System.h>
#include <Utilities/Callback/Function.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <Utilities/Time/Ticks.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>


namespace Mqtt {


// The events that the connection handler gets (Client::SetConnectionHandler). Connected follows a Connect that the server accepted, once the
// resubscribe has finished, with the outcome of the connect. Lost comes when a connection that was up is closed, with the status of the close,
// and Attempt comes before each automatic attempt, with noConnection.
enum class ConnectionEvent : uint8 {
	Connected,
	Lost,
	Attempt
};


// The empty member that a 5.0-only member is when the client is built for MQTT 3.1.1. [[no_unique_address]] makes it take no space.
struct Empty {
};


// A member that exists only in a client built for MQTT 5.0 (Version5() in the builder). Under 3.1.1 it is an empty class, so the 3.1.1 client
// keeps its size. The type is a template argument, so each member of this kind has its own empty class, and they do not share an address.
template <typename Type, bool built>
struct Version5Field {
	Type value{};
};


template <typename Type>
struct Version5Field<Type, false> {
};


// True when the builder chooses MQTT 5.0. A class member declared before the class's own version constant can ask it through this.
template <auto build>
inline constexpr bool buildsVersion5 = build().GetSettings().protocolVersion == ProtocolVersion::Version5;


// The Will of a client built by build: a 5.0 client keeps the Will Properties too, and a 3.1.1 client keeps the MQTT 3.1.1 Will.
template <auto build>
using ClientWill = std::conditional_t<buildsVersion5<build>, Version5::WillWithProperties, Will>;


// The connection handler of the reconnect module (see Client::SetConnectionHandler). With the module off it has no member.
template <typename HandlerType, bool built>
struct ConnectionHandlerField {
	HandlerType handler{};
};


template <typename HandlerType>
struct ConnectionHandlerField<HandlerType, false> {
};


// What the reconnect module keeps of the last Connect: the host, the port and the ConnectOptions, which Poll uses to connect again, and the backoff.
// wanted is true from a successful Connect until Disconnect. nextDelayMs is the wait before the next attempt, and nextAttemptMs is the clock time of
// that attempt. With the module off it has no members.
template <typename OptionsType, bool built>
struct ReconnectField {
	const char* host = nullptr;
	uint16 port = 0U;
	OptionsType options{};
	bool wanted = false;
	uint32 nextDelayMs = 0U;
	uint32 nextAttemptMs = 0U;
};


template <typename OptionsType>
struct ReconnectField<OptionsType, false> {
};


// The delivery handler of the QoS 1 and QoS 2 modules (see Client::SetDeliveryHandler). With the modules off it has no member, so the client that
// holds it takes no RAM for the handler.
template <typename HandlerType, bool built>
struct DeliveryHandlerField {
	HandlerType handler{};
};


template <typename HandlerType>
struct DeliveryHandlerField<HandlerType, false> {
};


template <auto build>
class Client {
public:
	// A User Property of MQTT 5.0 (section 2.2.2.2): a name and a value. The views must stay valid during the call that gives them.
	using UserProperty = Version5::StringPair;


	// The MQTT 5.0 properties of CONNECT that the client sets (section 3.1.2.11). The defaults are the spec's: a Session Expiry Interval of 0, which
	// ends the session with the network connection (MQTT-3.1.2-23); Request Problem Information 1; and Request Response Information 0. Only the
	// ConnectOptions of a 5.0 client holds them (see the properties member there).
	struct ConnectProperties {
		uint32 sessionExpiryIntervalSeconds = 0U;
		bool requestProblemInformation = true;
		bool requestResponseInformation = false;
		std::span<const UserProperty> userProperties{};
	};


	// The limits that the server gives in its CONNACK (MQTT 5.0 section 3.2.2.3), each with the spec's default when the server does not give it.
	// The client enforces them in Publish, Subscribe and the receive path (see the Version 5.0 section of the wiki). GetServerLimits() returns them.
	struct ServerLimits {
		uint16 receiveMaximum = 65535U;
		QualityOfService maximumQualityOfService = QualityOfService::ExactlyOnce;
		bool retainAvailable = true;
		std::optional<uint32> maximumPacketSize;
		uint16 topicAliasMaximum = 0U;
		bool wildcardSubscriptionAvailable = true;
		bool subscriptionIdentifiersAvailable = true;
		bool sharedSubscriptionAvailable = true;
		std::optional<uint16> serverKeepAliveSeconds;
	};


	// The arguments of Connect. The Will is the MQTT 3.1.1 Will, or the Will with its Will Properties in a client built for MQTT 5.0.
	struct ConnectOptions {
		// The Client Identifier (MQTT 3.1.3.1). Its bytes must be a UTF-8 string of at most 65535 bytes, or Connect returns invalidData.
		std::string_view clientIdentifier{};

		// The Clean Session flag (MQTT 3.1.2.4). With false, the server may keep the session of an earlier connection (Session Present).
		bool cleanSession = true;

		// The Keep Alive in seconds (MQTT 3.1.2.10). 0 turns the keep-alive off.
		uint16 keepAliveSeconds = 60U;

		std::optional<std::string_view> userName{};
		std::optional<std::span<const uint8>> password{};

		// The Will Message that the server publishes when the connection ends without a DISCONNECT (MQTT 3.1.2.5). Its views must stay valid
		// during Connect only: the CONNECT carries a copy. Its QoS is the server's delivery QoS and does not need the client's QoS module.
		// The whole CONNECT must fit MaxPacketSize, or Connect returns the Writer's error.
		std::optional<ClientWill<build>> will{};

		// How long Connect waits for the CONNACK, in milliseconds.
		uint32 timeoutMs = 5000U;

		// The MQTT 5.0 connect properties (ConnectProperties). Under 3.1.1 this is an empty class, which takes no space.
		[[no_unique_address]] std::conditional_t<buildsVersion5<build>, ConnectProperties, Empty> properties{};
	};


	// The MQTT 5.0 properties of a PUBLISH that the client sends (section 3.3.2.3). Each one is left out when it is not given. The views must stay valid
	// during the call that gives them. Only the PublishOptions of a 5.0 client hold them (see the properties member there).
	struct PublishProperties {
		// 0 for unspecified bytes and 1 for UTF-8 character data (section 3.3.2.3.2). Any other value returns invalidParameter.
		std::optional<uint8> payloadFormatIndicator{};
		std::optional<uint32> messageExpiryIntervalSeconds{};
		std::optional<std::string_view> contentType{};
		// A Topic Name with no wildcard (MQTT-3.3.2-14). Anything else returns invalidParameter.
		std::optional<std::string_view> responseTopic{};
		// The Correlation Data is binary, of at most 65535 bytes (section 3.3.2.3.6).
		std::optional<std::span<const uint8>> correlationData{};
		std::span<const UserProperty> userProperties{};
	};


	// The MQTT 5.0 properties of a PUBLISH that the client receives (section 3.3.2.3). The views are valid only during the call of the handler, as the
	// fields of Message are. subscriptionIdentifiers has one value for each subscription that matched the PUBLISH (section 3.3.2.3.8).
	struct MessageProperties {
		std::optional<uint8> payloadFormatIndicator;
		std::optional<uint32> messageExpiryIntervalSeconds;
		std::optional<std::string_view> contentType;
		std::optional<std::string_view> responseTopic;
		std::optional<std::span<const uint8>> correlationData;
		// The User Properties in the order the server sent them. Read them with GetCursor(), and each entry with AsStringPair().
		Version5::UserPropertyView userProperties;
		Version5::SubscriptionIdentifierList subscriptionIdentifiers;
	};


	// The fields of one PUBLISH that the server sent. The views are valid only during the call of the handler: they point into the receive buffer.
	struct MessageFields {
		std::string_view topic;
		std::span<const uint8> payload;
		QualityOfService quality = QualityOfService::AtMostOnce;
		bool retain = false;
		bool duplicate = false;
	};


	// A 5.0 client's Message adds the MQTT 5.0 properties (MessageProperties). A 3.1.1 client's Message is MessageFields alone, so its code is the same
	// as before the properties.
	struct MessageVersion5 : MessageFields {
		MessageProperties properties{};
	};


	using Message = std::conditional_t<buildsVersion5<build>, MessageVersion5, MessageFields>;

	// The arguments of the Publish overload that takes a quality. A quality above the one the builder built returns notSupported. The properties are the
	// MQTT 5.0 properties of the PUBLISH (PublishProperties); a 3.1.1 client has an empty member there.
	struct PublishOptions {
		QualityOfService quality = QualityOfService::AtMostOnce;
		bool retain = false;
		[[no_unique_address]] std::conditional_t<buildsVersion5<build>, PublishProperties, Empty> properties{};
	};


	// The arguments of the Subscribe overload of MQTT 5.0 that takes them (sections 3.8.2.1 and 3.8.3.1). The defaults are those of the Subscribe without
	// options: all flags false, Retain Handling 0, and no Subscription Identifier. No Local on a Shared Subscription is refused (MQTT-3.8.3-4). The views of
	// the user properties must stay valid during the call, and, with the reconnect module, for as long as the subscription exists, because the resubscribe
	// after a lost session sends them again.
	struct SubscribeOptions {
		bool noLocal = false;
		bool retainAsPublished = false;
		Version5::RetainHandling retainHandling = Version5::RetainHandling::SendAtSubscribe;
		// 1 to 268,435,455 (section 3.8.2.1.2). Zero and a larger value return invalidParameter.
		std::optional<uint32> subscriptionIdentifier{};
		std::span<const UserProperty> userProperties{};
	};

	// The handler that a message goes to: the handler of a subscription, or the catch-all of SetMessageHandler.
	using HandlerType = Callback::Function<void(const Message&)>;

	// The handler of the QoS 1 and QoS 2 outcomes (SetDeliveryHandler): called with ok when a PUBACK arrives for a PUBLISH at QoS 1, or a PUBCOMP
	// for one at QoS 2, and with noConnection for each PUBLISH, in either state, that a close leaves unacknowledged.
	using DeliveryHandlerType = Callback::Function<void(uint16 packetIdentifier, ResultStatus status)>;

	// The handler of the reconnect module's events (SetConnectionHandler). It has the reentrancy rules of the message handlers.
	using ConnectionHandlerType = Callback::Function<void(ConnectionEvent event, ResultStatus status)>;


private:
	using BuilderType = decltype(build());
	using TransportType = typename BuilderType::TransportType;

	static constexpr BuilderType builder = build();
	static constexpr bool checked = builder.Check();
	static_assert(checked, "MQTT: the client builder was not checked");

	static constexpr ClientSettings settings = builder.GetSettings();
	static constexpr std::size_t maxPacketSize = settings.maxPacketSize;
	static constexpr uint32 writeTimeoutMs = settings.writeTimeoutMs;
	static constexpr std::size_t subscriptionCount = settings.subscriptionCount;
	static constexpr std::size_t subscriptionMaxFilterLength = settings.subscriptionMaxFilterLength;
	static constexpr QualityOfService highestQuality = settings.highestQuality;
	static constexpr std::size_t inFlightCount = settings.inFlightCount;

	// True when the subscription table is built. The subscription code is constrained by it, or is under an if constexpr on it.
	static constexpr bool subscriptionsBuilt = subscriptionCount > 0U;

	// True when the reconnect module is built. Every reconnect code of the client is under an if constexpr on this value.
	static constexpr bool reconnectBuilt = settings.reconnect;
	static constexpr uint32 reconnectInitialDelayMs = settings.reconnectInitialDelayMs;
	static constexpr uint32 reconnectMaximumDelayMs = settings.reconnectMaximumDelayMs;

	// True when the QoS 1 module is built. Every QoS 1 code of the client is under an if constexpr on this value.
	static constexpr bool qualityOneBuilt = settings.highestQuality != QualityOfService::AtMostOnce;

	// True when the QoS 2 module is built, which builds the QoS 1 module too. Every QoS 2 code is under an if constexpr on this value.
	static constexpr bool qualityTwoBuilt = settings.highestQuality == QualityOfService::ExactlyOnce;

	// The entries of the inbound identifiers of QoS 2: one per outbound entry when the module is built, and none otherwise. They are used by the
	// default store only.
	static constexpr std::size_t inboundCount = qualityTwoBuilt ? inFlightCount : 0U;

	// The session store of the client: the caller's own (SessionStore<Store>()), or else the default, sized from the QualityOfService. A store that
	// keeps the session keeps it across a close with Clean Session 0, and Connect resumes it (ClientSessionStore.h, rule 7).
	using SessionStoreType = std::conditional_t<std::is_void_v<typename BuilderType::SessionStoreType>, ConnectionSessionStore<inFlightCount, inboundCount>,
		typename BuilderType::SessionStoreType>;
	static_assert(ClientSessionStore<SessionStoreType>, "MQTT: the session store must satisfy Mqtt::ClientSessionStore");

	static constexpr uint32 (*clockFunction)() = BuilderType::clockFunction;
	// The MQTT version of the client, from the builder (Version5()). Version311 by default. Every 5.0 code is under an if constexpr on version5.
	static constexpr ProtocolVersion version = settings.protocolVersion;
	static constexpr bool version5 = version == ProtocolVersion::Version5;
	static constexpr std::size_t assignedIdentifierLength = settings.assignedIdentifierLength;

	// The Topic Alias tables of TopicAliases() (ClientBuilder.h): the two counts, and the longest topic that an entry keeps. Each table is built only
	// for MQTT 5.0, and every alias code is under an if constexpr on its flag, or constrained by it.
	static constexpr std::size_t topicAliasInboundCount = settings.topicAliasInbound;
	static constexpr std::size_t topicAliasOutboundCount = settings.topicAliasOutbound;
	static constexpr std::size_t topicAliasMaxLength = settings.topicAliasMaxTopicLength;
	static constexpr bool inboundAliasesBuilt = version5 && topicAliasInboundCount > 0U;
	static constexpr bool outboundAliasesBuilt = version5 && topicAliasOutboundCount > 0U;

	// The options that a slot keeps for the resubscribe of the reconnect module: the SubscribeOptions of a 5.0 client, and nothing under 3.1.1.
	using SlotOptionsType = std::conditional_t<version5, SubscribeOptions, NoSlotOptions>;

	// One subscription slot of the table, with its handler and its filter.
	using SlotType = SubscriptionSlot<HandlerType, subscriptionMaxFilterLength, reconnectBuilt, SlotOptionsType>;

	// The Client Identifier that the server assigned in its CONNACK (MQTT 5.0 section 3.2.2.3.7), copied into the buffer that the builder sized. The
	// client keeps it, so the next connect and the session identity use it. A 5.0 client only.
	struct AssignedIdentifier {
		std::array<char, assignedIdentifierLength> bytes{};
		std::size_t size = 0U;
	};

	// One entry of a Topic Alias table: the topic that the alias names, its length, and the stamp of its last use, which the outbound policy takes for the
	// least recently used entry (ChooseOutboundAlias).
	struct TopicAliasEntry {
		std::array<char, topicAliasMaxLength> bytes{};
		std::size_t size = 0U;
		uint32 lastUse = 0U;
	};


	// The inbound table: one entry for each alias that the client accepts. Entry i is the topic of Topic Alias i + 1 (MQTT 5.0 section 3.3.2.3.4).
	struct InboundAliasTable {
		std::array<TopicAliasEntry, topicAliasInboundCount> entries{};
	};


	// The outbound table: one entry for each alias that the client may send, and the stamp that the next use takes.
	struct OutboundAliasTable {
		std::array<TopicAliasEntry, topicAliasOutboundCount> entries{};
		uint32 useStamp = 0U;
	};


	// The result of the outbound policy for one PUBLISH (ChooseOutboundAlias): the alias (0 for none), whether the topic is sent with it, which is when
	// the alias is new or redefined, and the index of the entry that holds the alias.
	struct OutboundAliasChoice {
		uint16 alias = 0U;
		bool sendTopic = true;
		std::size_t index = 0U;
	};


	// The transport the client drives. It is not owned: the caller keeps it for the life of the client.
	TransportType& transport;

	// The catch-all handler of incoming PUBLISH packets, for a message that no subscription takes. Empty until SetMessageHandler, and then
	// such a message is dropped.
	HandlerType messageHandler;

	PacketReceiver<maxPacketSize, version5> receiver;
	std::array<uint8, maxPacketSize> sendBuffer{};

	bool connected = false;
	bool pingOutstanding = false;

	// True while a message handler runs. The calls that would change the connection or the receive buffer from inside a handler return
	// busy, and Publish and Disconnect are allowed (see HandlePublish).
	bool dispatching = false;

	// The Clean Session flag of the current connection (MQTT 3.1.2.4), set by Connect. A close keeps the subscriptions and, with a store that keeps
	// the session, the session state only when this is false (CloseConnection).
	bool connectionCleanSession = true;
	uint16 keepAliveSeconds = 0U;

	// The next Packet Identifier (MQTT 3.1.1 section 2.3.1). It starts at 1 and skips 0 when it wraps. The SUBSCRIBE part, and the QoS 1 part,
	// use it, and each one skips an identifier that is in flight.
	uint16 nextPacketIdentifier = 1U;

	// The clock time at the end of the last write, and at the PINGREQ that is waiting for its PINGRESP.
	uint32 lastSendMs = 0U;
	uint32 pingSentMs = 0U;

	// The subscriptions and the acknowledgement that a Subscribe or an Unsubscribe waits for. With no Subscriptions() in the builder this is
	// an empty class with no members, and it takes no space.
	[[no_unique_address]] SubscriptionTable<HandlerType, subscriptionCount, subscriptionMaxFilterLength, reconnectBuilt, SlotOptionsType> subscriptions{};

	// The handler of the QoS 1 and QoS 2 outcomes (SetDeliveryHandler). With the QoS 1 module off it has no member.
	[[no_unique_address]] DeliveryHandlerField<DeliveryHandlerType, qualityOneBuilt> deliveryHandler{};

	// The session store: the state of the QoS 1 and QoS 2 messages in flight, and the inbound identifiers of QoS 2 (MQTT 3.1.1 section 4.3.3).
	// With the default store and the modules off, it is an empty class.
	[[no_unique_address]] SessionStoreType sessionStore{};

	// The connection handler of the reconnect module, and the arguments of the last Connect that it keeps. With the module off both are empty.
	[[no_unique_address]] ConnectionHandlerField<ConnectionHandlerType, reconnectBuilt> connectionHandler{};
	[[no_unique_address]] ReconnectField<ConnectOptions, reconnectBuilt> reconnection{};

	// The MQTT 5.0 state of the connection (see the header): the server's limits from its CONNACK, the reason code of the last packet that carried
	// one, and the Client Identifier that the server assigned. Each one is empty under 3.1.1.
	[[no_unique_address]] Version5Field<ServerLimits, version5> serverLimits{};
	[[no_unique_address]] Version5Field<Version5::ReasonCode, version5> lastReasonCode{};
	[[no_unique_address]] Version5Field<AssignedIdentifier, version5> assignedIdentifier{};
	// True while a close is the reply to a DISCONNECT of the server, which needs no DISCONNECT of the client (MQTT 5.0 section 3.14.4).
	[[no_unique_address]] Version5Field<bool, version5> serverDisconnecting{};

	// The Topic Alias tables of TopicAliases(). Each one is empty when its table is not built, and each is cleared on every connection: an alias belongs
	// to the connection that defined it (MQTT-3.3.2-7).
	[[no_unique_address]] Version5Field<InboundAliasTable, inboundAliasesBuilt> inboundAliases{};
	[[no_unique_address]] Version5Field<OutboundAliasTable, outboundAliasesBuilt> outboundAliases{};


public:
	explicit Client(TransportType& transportRef) requires std::is_default_constructible_v<SessionStoreType> : transport(transportRef) {
	}


	// The client with a session store of the caller's own (SessionStore<Store>()), given by value. The store is moved into the client, so the
	// caller builds it and loads it first (an EBDB store needs its Load() before the first Connect, see EbdbSessionStore.h). The client keeps the
	// moved store for its life. A move copies the store's RAM, so the store is built once, before the client.
	explicit Client(TransportType& transportRef, SessionStoreType&& store) : transport(transportRef), sessionStore(std::move(store)) {
	}


	// Opens the transport to host and port, sends CONNECT and waits for the CONNACK until options.timeoutMs has passed. It returns:
	//   ok             the server accepted the connection (CONNACK code 0), and the session is resumed or started (see below);
	//   busy           the client is already connected, or the call is made from a message handler; nothing is sent;
	//   timeout        no CONNACK arrived in time;
	//   protocolError  the first packet was not a CONNACK, or the CONNACK broke a MUST (Session Present with a non-zero code, or with
	//                  CleanSession set, MQTT-3.2.2-1), or its code is reserved;
	//   notSupported, invalidParameter, serviceUnavailable, authenticationFailed, authorizationFailed
	//                  the server refused the connection with code 1, 2, 3, 4 or 5 (MQTT 3.1.1 section 3.2.2.3, Table 3.1), as the mapping
	//                  of ConnectReturnStatus gives;
	//   anything else  the transport's error, the error of the packet decoder, or the write error of a resend (see below).
	// A refused connection, and every error after the connection opened, closes the transport. A CONNECT that does not fit the send
	// buffer returns bufferOverflow, and then the transport is closed.
	//
	// The session (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2 and 4.1). With Clean Session 1 the client first discards the session it holds, before
	// CONNECT is sent (MQTT-3.1.2-6): each kept outbound entry is reported with noConnection, and the store and the subscriptions are cleared.
	// With Clean Session 0 and an accepted CONNACK, Session Present decides:
	//   1  the server has the session. The client resends each kept outbound entry, in the order it was first sent (section 4.6): an entry that
	//      waits for its PUBACK or PUBREC goes out as a PUBLISH with DUP 1, the same Packet Identifier, topic, payload, QoS and retain (MQTT-4.4.0-1,
	//      MQTT-3.3.1-1), and an entry that waits for its PUBCOMP goes out as a PUBREL (MQTT-4.4.0-1). Then Connect returns ok. A write that fails
	//      during the resend closes the connection and returns the error, and the entries stay kept, because the session is still kept. With the
	//      default store nothing is kept, so the resend sends nothing.
	//   0  the server has no session (MQTT-3.2.2-3). Section 3.2.2.2 lets the client choose to proceed with the session or to disconnect when
	//      Session Present is not what it expects, and this client proceeds with a new session: each kept outbound entry is reported with
	//      noConnection, the store is cleared, and the subscriptions are cleared, because the server holds none of them. The caller subscribes again.
	//      With the reconnect module, an automatic attempt keeps the subscriptions and subscribes them again (see ResubscribeAll), and so does a
	//      Clean Session 1 attempt, since the server has no session and the table is the client's only copy of the subscriptions.
	//
	// The reconnect module (Reconnect() in the builder). Each Connect by the caller keeps its host, port and options for Poll, as views: the caller
	// keeps the host string, the Client Identifier, the User Name, the Password and the Will alive while the client may reconnect. A Connect by the
	// caller resets the backoff. A successful Connect arms the module, and it stays armed until Disconnect: while it is armed and the client is not
	// connected, Poll makes the next attempt. A Connect that fails leaves the client disconnected, and with the module armed the next attempt comes
	// after the initial delay. A Connect that fails after its CONNACK does not arm the module.
	ResultStatus Connect(const char* host, uint16 port, const ConnectOptions& options) {
		if (dispatching || connected) {
			return ResultStatus::busy;
		}

		// A Connect by the caller is the connection that Poll repeats after a loss, and it resets the backoff (see Reconnect in ClientBuilder.h).
		if constexpr (reconnectBuilt) {
			reconnection.host = host;
			reconnection.port = port;
			reconnection.options = options;
			reconnection.nextDelayMs = reconnectInitialDelayMs;
		}

		ResultStatus status = ConnectTo(host, port, options, false);
		if constexpr (reconnectBuilt) {
			if (status != ResultStatus::ok && reconnection.wanted) {
				ScheduleAttempt();
			}
		}

		return status;
	}


	// Sends one PUBLISH at QoS 0 (MQTT 3.1.1 section 3.3). The head (fixed and variable header) is written into the send buffer, and the payload
	// is written from the caller's span with a second write, so a payload larger than MaxPacketSize is sent in full. A payload that is empty
	// is not written. It returns noConnection when the client is not connected, and the transport's error otherwise.
	ResultStatus Publish(std::string_view topic, std::span<const uint8> payload, bool retain = false) {
		if (!connected) {
			return ResultStatus::noConnection;
		}

		if constexpr (version5) {
			return PublishVersion5(topic, payload, retain, PublishProperties{});
		}

		PublishPacket packet;
		packet.topic = topic;
		packet.payload = payload;
		packet.retain = retain;

		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.EncodeHead(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok || payload.empty()) {
			return status;
		}

		return Send(payload);
	}


	// Sends one PUBLISH at the quality of options (MQTT 3.1.1 section 4.3). At QoS 0 this is the Publish above, and the result is 0, as a QoS 0
	// PUBLISH has no Packet Identifier. At QoS 1 the call takes a free entry of the outbound table, and an identifier that no entry holds
	// (section 2.3.1), sends the PUBLISH, and returns the identifier. The PUBACK of that identifier frees the entry and calls the delivery
	// handler with ok (section 4.3.2). At QoS 2 the entry waits for the PUBREC, which the client answers with a PUBREL and then waits for the
	// PUBCOMP, which frees the entry and calls the delivery handler with ok (section 4.3.3). The default store does not copy the payload, so the caller's
	// bytes must stay valid until the call returns; a store that keeps copies (MemorySessionStore) takes its own. Within one connection nothing is
	// resent. After a reconnect with Clean Session 0, a store that keeps the session resends its entries (section 4.4, see Connect). An entry that
	// a close frees, which is every one when the store does not keep the session, is reported with noConnection, in either state.
	//
	// It returns:
	//   ok (with the identifier)  the PUBLISH was sent;
	//   filled        QoS 1 or 2 and every entry of the outbound table is in use; nothing is sent;
	//   notSupported  the quality is above the one the builder built (QualityOfService); nothing is sent;
	//   noConnection  the client is not connected; nothing is sent;
	//   otherwise     the write's error, and the connection is closed. The entry is not taken, so no delivery report follows this error.
	// The quality is a value of the call, not of the type, so a quality above the built one is refused at run time, never at compile time.
	// A Publish from a message handler is allowed, as the Publish above is.
	Result<uint16> Publish(std::string_view topic, std::span<const uint8> payload, const PublishOptions& options) {
		if (!connected) {
			return ResultStatus::noConnection;
		}

		if (static_cast<uint8>(options.quality) > static_cast<uint8>(highestQuality)) {
			return ResultStatus::notSupported;
		}

		// Under MQTT 5.0 the publish is PublishOptionsVersion5: the server's limits, the properties, and the quality.
		if constexpr (version5) {
			return PublishOptionsVersion5(topic, payload, options);
		}

		if (options.quality == QualityOfService::AtMostOnce) {
			ResultStatus status = Publish(topic, payload, options.retain);
			if (status != ResultStatus::ok) {
				return status;
			}

			return static_cast<uint16>(0U);
		}

		if constexpr (qualityOneBuilt) {
			return PublishInFlight(topic, payload, options.retain, options.quality);
		}

		return ResultStatus::notSupported;
	}


	// The Publish with options under MQTT 5.0. The server's Maximum QoS and Retain Available refuse a PUBLISH before anything is sent (MQTT-3.2.2-11 and
	// MQTT-3.2.2-14), and so do the PUBLISH properties (CheckPublishProperties): a refused PUBLISH sends and stores nothing. Then a QoS 0 PUBLISH is
	// written with its properties, or a QoS 1 or QoS 2 one is put in flight with them.
	Result<uint16> PublishOptionsVersion5(std::string_view topic, std::span<const uint8> payload, const PublishOptions& options) requires version5 {
		ResultStatus limitStatus = CheckServerQuality(options.quality);
		if (limitStatus != ResultStatus::ok) {
			return limitStatus;
		}

		limitStatus = CheckServerRetain(options.retain);
		if (limitStatus != ResultStatus::ok) {
			return limitStatus;
		}

		ResultStatus propertyStatus = CheckPublishProperties(options.properties);
		if (propertyStatus != ResultStatus::ok) {
			return propertyStatus;
		}

		if (options.quality == QualityOfService::AtMostOnce) {
			ResultStatus status = PublishVersion5(topic, payload, options.retain, options.properties);
			if (status != ResultStatus::ok) {
				return status;
			}

			return static_cast<uint16>(0U);
		}

		if constexpr (qualityOneBuilt) {
			return PublishInFlightVersion5(topic, payload, options.retain, options.quality, options.properties);
		}

		return ResultStatus::notSupported;
	}


	// Sets the handler of the QoS 1 outcomes (see DeliveryHandlerType). An empty handler removes it. It may be called from a message handler, as
	// SetMessageHandler may. With the QoS 1 module off the call does not compile. It is a member template, so an explicit instantiation of the
	// client does not instantiate it, and its static_assert names the module when a caller uses it with the module off.
	template <bool built = qualityOneBuilt>
	void SetDeliveryHandler(DeliveryHandlerType handler) {
		static_assert(built, "MQTT: SetDeliveryHandler() needs the QoS 1 module: give the builder .QualityOfService(QualityOfService::AtLeastOnce)");
		deliveryHandler.handler = handler;
	}


	// Receives and handles packets until the in-flight table is empty, or until timeoutMs has passed. The receive step is the one of Poll
	// (ReceiveStep), so the keep-alive is served while it waits. It returns:
	//   ok             every PUBLISH at QoS 1 has its PUBACK, and every PUBLISH at QoS 2 has its PUBCOMP, and each one reached the delivery
	//                  handler with ok. The PUBREC and the PUBREL of a QoS 2 entry are taken on the way, as Poll takes them;
	//   timeout        timeoutMs passed with an entry still in flight. The connection stays open and the entry stays in flight, because the
	//                  acknowledgement may still come: the caller may call Flush or Poll again, or Disconnect;
	//   noConnection   the client is not connected, or a close came while it waited (the close reported the entries with noConnection);
	//   busy           it is called from a message handler (nothing is received);
	//   otherwise      the error that closed the connection.
	// With the QoS 1 module off the call does not compile. It is a member template, as SetDeliveryHandler is (see there).
	template <bool built = qualityOneBuilt>
	ResultStatus Flush(uint32 timeoutMs) {
		static_assert(built, "MQTT: Flush() needs the QoS 1 module: give the builder .QualityOfService(QualityOfService::AtLeastOnce)");
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		if (sessionStore.GetOutboundCount() == 0U) {
			return ResultStatus::ok;
		}

		uint32 since = Now();
		while (true) {
			bool expired = false;
			ResultStatus status = ReceiveStep(since, timeoutMs, expired);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (!connected) {
				return ResultStatus::noConnection;
			}

			if (sessionStore.GetOutboundCount() == 0U) {
				return ResultStatus::ok;
			}

			if (expired) {
				return ResultStatus::timeout;
			}
		}
	}


	// Receives and handles packets for timeoutMs of the clock, and keeps the keep-alive. Each pass of the loop is the receive step that the
	// waits of Subscribe and Unsubscribe share (ReceiveStep): the keep-alive is serviced at the current time, one Receive reads at most once
	// with the time left, and a packet that came is handled and released. Once timeoutMs has passed, the pass takes only what is already
	// readable and does not wait, and with no packet Poll returns ok. So Poll(0) takes what is readable at once and returns, and a keep-alive
	// time that falls exactly at the end of timeoutMs is served before Poll returns.
	//
	// The packets it handles are described at HandlePacket: a PUBLISH goes to the subscriptions and the catch-all (section 3.3), a PINGRESP
	// clears the outstanding PINGREQ (section 3.12.4), and an acknowledgement that a Subscribe or Unsubscribe awaits is taken by that call.
	// Any other packet is refused as described in the header. A malformed packet (decoder error) and a packet larger than MaxPacketSize
	// (PacketReceiver, outOfRange) also close the connection and return the error.
	//
	// Reconnect (the reconnect module). When the client is not connected and the module wants the connection back, Poll waits for the next attempt,
	// and it returns noConnection when timeoutMs passes first. When the attempt is due within timeoutMs, Poll makes it: a blocking Connect with the kept
	// options. Its result is the attempt's status, which is ok when the connection came back, and the attempt can take the kept timeoutMs longer than
	// the timeoutMs of this call. While disconnected, the wait is System::DelayMs, as the platform gives it, since there is no transport read to wait
	// in. A loss inside a receive step returns that step's status, and the next Poll starts the backoff. A call from a message handler returns busy.
	//
	// Keep-alive (MQTT 3.1.1 section 3.1.2.10). A Keep Alive of 0 sends no PINGREQ and never closes for inactivity. Otherwise a PINGREQ is sent
	// when the Keep Alive time has passed since the last write, and no further PINGREQ is sent while one is outstanding. A PINGRESP that
	// does not arrive within the Keep Alive time after the PINGREQ closes the connection and returns timeout. The spec says the client SHOULD
	// close the network connection in that case, and it does not give the time, so the Keep Alive time is used.
	//
	// It returns busy when it is called from a message handler (nothing is received). It returns noConnection when the client is not
	// connected, when a peer close comes while polling, or when a message handler called Disconnect: the receive buffer is then reset, and
	// the loop does not read it again. Otherwise it returns the error that closed the connection.
	ResultStatus Poll(uint32 timeoutMs) {
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			if constexpr (reconnectBuilt) {
				if (reconnection.wanted) {
					return PollReconnect(timeoutMs);
				}
			}

			return ResultStatus::noConnection;
		}

		uint32 since = Now();
		while (true) {
			bool expired = false;
			ResultStatus status = ReceiveStep(since, timeoutMs, expired);
			if (status != ResultStatus::ok) {
				return status;
			}

			if (!connected) {
				return ResultStatus::noConnection;
			}

			if (expired) {
				return ResultStatus::ok;
			}
		}
	}


	// Sets the connection handler of the reconnect module: it is called with Connected after a Connect that the server accepted, once the resubscribe
	// has finished, with the outcome of the connect; with Lost when a connection that was up closes, with the status of the close; and with Attempt
	// before each automatic attempt, with noConnection (see ConnectionEvent). A Lost that a resubscribe causes comes before its Connected. It has the
	// reentrancy rules of the message handlers: Publish and Disconnect are allowed, and Connect, Subscribe, Poll and the rest return busy. An empty
	// Callback::Function removes it. With the reconnect module off the call does not compile. It is a member template, as SetDeliveryHandler is.
	template <bool built = reconnectBuilt>
	void SetConnectionHandler(ConnectionHandlerType handler) {
		static_assert(built, "MQTT: SetConnectionHandler() needs the reconnect module: give the builder .Reconnect()");
		connectionHandler.handler = handler;
	}


	// Sets the catch-all handler of the incoming PUBLISH packets. It gets each message that no subscription takes (see Subscribe). Without
	// a handler, such a message is dropped. An empty Callback::Function removes the handler. It may be called from a message handler.
	void SetMessageHandler(HandlerType handler) {
		messageHandler = handler;
	}


	// Subscribes to a Topic Filter at QoS 0 (MQTT 3.1.1 section 3.8). It is the Subscribe with the quality below, at AtMostOnce.
	template <bool built = subscriptionsBuilt>
	ResultStatus Subscribe(std::string_view filter, HandlerType handler, uint32 timeoutMs = 5000U) {
		return Subscribe(filter, handler, QualityOfService::AtMostOnce, timeoutMs);
	}


	// Subscribes to a Topic Filter at the quality requested (MQTT 3.1.1 section 3.8.3). The filter is checked (Topic::IsValidFilter), and its
	// length against the builder's maxFilterLength: a filter that is invalid or has no handler returns invalidParameter, and a longer one
	// outOfRange. A quality above the one the builder built returns notSupported. These are returned with nothing sent. The filter is copied,
	// so the caller's string need not outlive the call.
	//
	// A SUBSCRIBE for a filter that is already subscribed replaces that subscription (section 3.8.4): the handler is replaced, and the packet
	// is sent again. With no free slot the call returns filled, with nothing sent. Otherwise the slot is taken and its handler is active from
	// the moment the SUBSCRIBE is sent, because the server may send matching PUBLISH packets before the SUBACK (section 3.8.4). The call then
	// waits for the SUBACK with its Packet Identifier for timeoutMs, and it receives the other packets as Poll does.
	//
	// The SUBACK return code (section 3.9.3), one for the one Topic Filter sent:
	//   0x00, 0x01, 0x02  ok: the slot stays subscribed. The server may grant a QoS lower than the one requested, and then the messages come
	//         at the lower QoS (section 3.8.4). A grant above the requested QoS is a protocol error below.
	//   0x80  nack: the server refused the filter. The slot is freed, and the connection stays open.
	//   a code above the requested QoS  protocolError: the server granted a QoS above the requested one. The QoS of a message is the lower of
	//         its own and the granted one (section 3.8.4, MQTT-3.8.4-5 and MQTT-3.8.4-6), so a grant above the request is a violation; the
	//         connection is closed (section 4.8).
	// A SUBACK with another Packet Identifier, or with a number of return codes that is not one, is protocolError and closes the connection
	// (MQTT-3.8.4-2, MQTT-3.8.4-5). A timeout closes the connection and returns timeout. A late SUBACK would then be one that nothing awaits,
	// which is a protocol error, and the server may keep the subscription; the close drops the wait,
	// and the slot is kept or cleared as CloseConnection decides for the connection's Clean Session (a kept slot may be one that the server
	// holds). The Keep Alive still runs during the wait, and its timeout returns timeout too.
	//
	// Not connected returns noConnection. Called from a message handler it returns busy. A write error closes the connection and returns it.
	template <bool built = subscriptionsBuilt>
	ResultStatus Subscribe(std::string_view filter, HandlerType handler, QualityOfService quality, uint32 timeoutMs = 5000U) {
		static_assert(built, "MQTT: Subscribe() needs a subscription table: give the builder .Subscriptions(count)");
		if constexpr (version5) {
			return SubscribeVersion5(filter, handler, quality, SubscribeOptions{}, timeoutMs);
		}

		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		if (!handler) {
			return ResultStatus::invalidParameter;
		}

		if (!Topic::IsValidFilter(filter)) {
			return ResultStatus::invalidParameter;
		}

		if (filter.size() > subscriptionMaxFilterLength) {
			return ResultStatus::outOfRange;
		}

		if (static_cast<uint8>(quality) > static_cast<uint8>(highestQuality)) {
			return ResultStatus::notSupported;
		}

		// A repeated filter takes its own slot again, so its handler is replaced (MQTT 3.1.1 section 3.8.4).
		SlotType* slot = subscriptions.FindFilter(filter);
		if (slot == nullptr) {
			slot = subscriptions.FindFreeSlot();
			if (slot == nullptr) {
				return ResultStatus::filled;
			}
		}

		uint16 identifier = TakePacketIdentifier();
		std::size_t length = 0U;
		ResultStatus status = EncodeSubscribe(identifier, filter, quality, length);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The slot takes the handler, and the quality for a resubscribe, before the packet is sent: a PUBLISH may come before the SUBACK.
		subscriptions.Store(*slot, filter, handler);
		if constexpr (reconnectBuilt) {
			slot->requested.quality = quality;
		}

		// The granted QoS is the code itself (0, 1 or 2), and it may be lower than the one requested, never higher (MQTT 3.8.4).
		return SendSubscribe(*slot, quality, identifier, length, timeoutMs);
	}


	// Subscribes to a Topic Filter with the options of MQTT 5.0 (sections 3.8.2.1 and 3.8.3.1): No Local, Retain As Published, Retain Handling, the
	// Subscription Identifier and the User Properties. The result is that of the Subscribe above, with these refusals, all made before anything is sent or
	// stored: invalidParameter for a Subscription Identifier of 0 or above 268,435,455, for a Retain Handling of 3, for a No Local on a Shared Subscription
	// (MQTT-3.8.3-4), and for a User Property that is not valid UTF-8; notSupported for a Subscription Identifier when the server gave Subscription
	// Identifiers Available 0 (section 3.2.2.3.12). The slot keeps the options, so the reconnect module resubscribes with them. The Reason Code of the SUBACK
	// is kept, and GetLastReasonCode returns it after the call, since the call sends one Topic Filter.
	template <bool built = subscriptionsBuilt>
	ResultStatus Subscribe(std::string_view filter, HandlerType handler, QualityOfService quality, const SubscribeOptions& options, uint32 timeoutMs = 5000U) requires version5 {
		static_assert(built, "MQTT: Subscribe() needs a subscription table: give the builder .Subscriptions(count)");
		return SubscribeVersion5(filter, handler, quality, options, timeoutMs);
	}


	// The Subscribe of MQTT 5.0 (sections 3.8 and 3.9): the checks and the wait of the Subscribe above, with the SUBSCRIBE that EncodeSubscribeVersion5
	// encodes from the options. The filter checks of the server's limits (CheckFilter) and the options checks (CheckSubscribeOptions) run before the slot.
	ResultStatus SubscribeVersion5(std::string_view filter, HandlerType handler, QualityOfService quality, const SubscribeOptions& options, uint32 timeoutMs) requires version5 && subscriptionsBuilt {
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		if (!handler) {
			return ResultStatus::invalidParameter;
		}

		if (!Topic::IsValidFilter(filter)) {
			return ResultStatus::invalidParameter;
		}

		if (filter.size() > subscriptionMaxFilterLength) {
			return ResultStatus::outOfRange;
		}

		if (static_cast<uint8>(quality) > static_cast<uint8>(highestQuality)) {
			return ResultStatus::notSupported;
		}

		// A wildcard or a shared filter that the server does not support is refused before anything is sent (MQTT 5.0 sections 3.2.2.3.11 and 3.2.2.3.13).
		ResultStatus filterStatus = CheckFilter(filter);
		if (filterStatus != ResultStatus::ok) {
			return filterStatus;
		}

		ResultStatus optionsStatus = CheckSubscribeOptions(filter, options);
		if (optionsStatus != ResultStatus::ok) {
			return optionsStatus;
		}

		// A repeated filter takes its own slot again, so its handler is replaced (MQTT 3.1.1 section 3.8.4).
		SlotType* slot = subscriptions.FindFilter(filter);
		if (slot == nullptr) {
			slot = subscriptions.FindFreeSlot();
			if (slot == nullptr) {
				return ResultStatus::filled;
			}
		}

		uint16 identifier = TakePacketIdentifier();
		std::size_t length = 0U;
		ResultStatus status = EncodeSubscribeVersion5(identifier, filter, quality, options, length);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The slot takes the handler, and the quality and the options for a resubscribe, before the packet is sent: a PUBLISH may come before the SUBACK.
		subscriptions.Store(*slot, filter, handler);
		if constexpr (reconnectBuilt) {
			slot->requested.quality = quality;
			slot->requested.options = options;
		}

		return SendSubscribe(*slot, quality, identifier, length, timeoutMs);
	}


	// Unsubscribes from a Topic Filter that is subscribed, with UNSUBSCRIBE (MQTT 3.1.1 section 3.10), and waits for its UNSUBACK for timeoutMs.
	// The filter is compared character by character with the subscribed ones. A filter that is not subscribed returns notFound, with nothing
	// sent. The slot stays active until the UNSUBACK arrives, because the server may still deliver messages until then (section 3.10.4), so
	// a message in between reaches the handler. A timeout closes the connection and returns timeout, as Subscribe does.
	//
	// Not connected returns noConnection. Called from a message handler it returns busy.
	template <bool built = subscriptionsBuilt>
	ResultStatus Unsubscribe(std::string_view filter, uint32 timeoutMs = 5000U) {
		static_assert(built, "MQTT: Unsubscribe() needs a subscription table: give the builder .Subscriptions(count)");
		if (dispatching) {
			return ResultStatus::busy;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		SlotType* slot = subscriptions.FindFilter(filter);
		if (slot == nullptr) {
			return ResultStatus::notFound;
		}

		if constexpr (version5) {
			return UnsubscribeVersion5(slot, timeoutMs);
		}

		uint16 identifier = TakePacketIdentifier();
		std::array<std::string_view, 1> filters{ slot->Filter() };
		UnsubscribePacket packet{ identifier, TopicFilterList(std::span<const std::string_view>(filters)) };
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForAcknowledgement(PacketType::UnsubscribeAcknowledge, identifier, timeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		slot->active = false;
		return ResultStatus::ok;
	}


	// The UNSUBSCRIBE of MQTT 5.0 for a slot that is found: the packet must fit the server's Maximum Packet Size (MQTT-3.2.2-15). The UNSUBACK's Reason
	// Code decides the slot (section 3.11.3, Table 3-9). 0x00 Success (the subscription is deleted) and 0x11 No subscription existed (the client's slot is
	// the stale one) both free the slot, and return ok. A Reason Code of 0x80 or above means the Unsubscribe could not be completed, so the server may still
	// hold the subscription: the slot stays active, so its messages still reach the handler, and the call returns nack. Otherwise it waits as 3.1.1 does.
	ResultStatus UnsubscribeVersion5(SlotType* slot, uint32 timeoutMs) requires version5 && subscriptionsBuilt {
		uint16 identifier = TakePacketIdentifier();
		std::array<std::string_view, 1> filters{ slot->Filter() };
		Version5::UnsubscribePacket packet;
		packet.packetIdentifier = identifier;
		packet.filters = Version5::TopicFilterList(std::span<const std::string_view>(filters));
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CheckServerPacketSize(writer.GetSize());
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForAcknowledgement(PacketType::UnsubscribeAcknowledge, identifier, timeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		if (IsFailureReason(static_cast<Version5::ReasonCode>(subscriptions.pending.returnCode))) {
			return ResultStatus::nack;
		}

		slot->active = false;
		return ResultStatus::ok;
	}


	// Sends DISCONNECT (MQTT 3.1.1 section 3.14), then closes the transport and resets the receiver. After sending DISCONNECT the client
	// MUST close the network connection (section 3.14.4, MQTT-3.14.4-1), so the close happens whether or not the write succeeded. The close
	// keeps or drops the subscriptions and the session as CloseConnection decides: with Clean Session 0 they are kept for the next Connect. It may be called from a message
	// handler: the loop that delivered the message then returns noConnection, and does not read the reset receiver. It returns noConnection
	// when the client is not connected, and the write's error otherwise.
	ResultStatus Disconnect() {
		// The reconnect module stops here, before the close, so the close is not a loss (see CloseConnection).
		if constexpr (reconnectBuilt) {
			reconnection.wanted = false;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		// Under MQTT 5.0 the short form is sent: Reason Code 0x00 with no properties (MQTT 5.0 section 3.14.2.1).
		if constexpr (version5) {
			return CloseConnection(WriteDisconnectVersion5(Version5::ReasonCode::NormalDisconnection));
		}

		DisconnectPacket packet;
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		if (status == ResultStatus::ok) {
			status = transport.Write(std::span<const uint8>(sendBuffer.data(), writer.GetSize()), writeTimeoutMs);
		}

		return CloseConnection(status);
	}


	// Sends DISCONNECT with a Reason Code of MQTT 5.0 (section 3.14.2.1), then closes the connection as Disconnect does. Only the codes that a client
	// may send are accepted (Table 3-10, see IsClientDisconnectReasonCode): another code returns invalidParameter, and nothing is sent or closed. A
	// packet that is larger than the server's Maximum Packet Size is not sent, and the call returns bufferOverflow, after the close (MQTT-3.2.2-15).
	// It returns noConnection when the client is not connected, and the write's error otherwise. The reconnect module stops, as Disconnect() does.
	ResultStatus Disconnect(Version5::ReasonCode reason) requires version5 {
		if (!Version5::IsClientDisconnectReasonCode(reason)) {
			return ResultStatus::invalidParameter;
		}

		if constexpr (reconnectBuilt) {
			reconnection.wanted = false;
		}

		if (!connected) {
			return ResultStatus::noConnection;
		}

		return CloseConnection(WriteDisconnectVersion5(reason));
	}


	bool IsConnected() const {
		return connected;
	}


	// The limits of the last CONNACK that was accepted (MQTT 5.0 section 3.2.2.3), each with its default when the server did not give it. A 5.0 client
	// only: under 3.1.1 the call does not compile.
	const ServerLimits& GetServerLimits() const requires version5 {
		return serverLimits.value;
	}


	// The Reason Code of the last packet that carried one, as MQTT 5.0 gives it: the CONNACK of a refused connection, the SUBACK, the PUBACK, PUBREC and
	// PUBCOMP, and the DISCONNECT of the server. It starts at Success. A 5.0 client only.
	Version5::ReasonCode GetLastReasonCode() const requires version5 {
		return lastReasonCode.value;
	}


	// The session store of the client, for the application: for example, to read the persistence status of an EBDB store
	// (EbdbSessionStore.h). The application does not change the store while the client may use it.
	SessionStoreType& GetSessionStore() {
		return sessionStore;
	}


	const SessionStoreType& GetSessionStore() const {
		return sessionStore;
	}


private:
	// Opens the transport and sends CONNECT, then waits for the CONNACK, and resumes the session (see Connect for the results). It is the body of
	// Connect, and it is also the attempt of the reconnect module (automatic true). A caller's Connect discards the subscriptions with Clean
	// Session 1, or with another identity, as Connect documents. An automatic attempt keeps them, because the attempt is for the same session.
	// After an accepted CONNACK, the session is resumed; then, when the server has no session, the reconnect module resubscribes each slot
	// (ResubscribeAll). The connected event is raised last, with the status (see ConnectionEvent). The client is armed for the reconnect module only
	// when the connect succeeds, so a connect that fails after its CONNACK leaves the client disconnected and not wanted, with no automatic attempt.
	ResultStatus ConnectTo(const char* host, uint16 port, const ConnectOptions& options, bool automatic) {
		if constexpr (version5) {
			return ConnectToVersion5(host, port, options, automatic);
		} else {
			ResultStatus status = transport.Open(host, port);
			if (status != ResultStatus::ok) {
				return status;
			}

			receiver.Reset();
			pingOutstanding = false;
			keepAliveSeconds = options.keepAliveSeconds;
			connectionCleanSession = options.cleanSession;
			// A kept session belongs to the server and the identity that made it. A Connect with Clean Session 0 to another server, or with another
			// Client Identifier or User Name, does not resume it: its messages would go to a server or an identity that never had them. The store
			// keeps the identity key, so a store that survives a reboot keeps it too.
			bool otherIdentity = false;
			uint32 identityKey = 0U;
			if constexpr (SessionStoreType::keepsSession) {
				identityKey = SessionKey(host, port, options.clientIdentifier, options.userName);
				otherIdentity = identityKey != sessionStore.GetIdentity();
			}

			if (options.cleanSession || otherIdentity) {
				DiscardSession(automatic);
			}

			if constexpr (SessionStoreType::keepsSession) {
				sessionStore.SetIdentity(identityKey);
			}

			ConnectPacket packet;
			packet.cleanSession = options.cleanSession;
			packet.keepAliveSeconds = options.keepAliveSeconds;
			packet.clientIdentifier = options.clientIdentifier;
			packet.userName = options.userName;
			packet.password = options.password;
			packet.will = options.will;

			Writer writer{ std::span<uint8>(sendBuffer) };
			status = packet.Encode(writer);
			if (status != ResultStatus::ok) {
				transport.Close();
				return status;
			}

			status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
			if (status != ResultStatus::ok) {
				return status;
			}

			bool sessionPresent = false;
			status = WaitForConnectAcknowledge(options.cleanSession, options.timeoutMs, sessionPresent);
			if (status != ResultStatus::ok) {
				return status;
			}

			status = ResumeSession(options.cleanSession, sessionPresent, automatic);
			if constexpr (reconnectBuilt) {
				if constexpr (subscriptionCount > 0U) {
					if (status == ResultStatus::ok && !sessionPresent) {
						status = ResubscribeAll(options.timeoutMs);
					}
				}

				if (status == ResultStatus::ok) {
					reconnection.wanted = true;
				}

				NotifyConnection(ConnectionEvent::Connected, status);
			}

			return status;
		}
	}


	// The Connect of MQTT 5.0: the same steps as ConnectTo, with the 5.0 CONNECT and CONNACK (SendConnectVersion5, WaitForConnectAcknowledgeVersion5).
	ResultStatus ConnectToVersion5(const char* host, uint16 port, const ConnectOptions& options, bool automatic) requires version5 {
		ResultStatus status = transport.Open(host, port);
		if (status != ResultStatus::ok) {
			return status;
		}

		receiver.Reset();
		pingOutstanding = false;
		// The Topic Aliases belong to one connection (MQTT-3.3.2-7), so both tables start empty on each connection.
		if constexpr (inboundAliasesBuilt) {
			inboundAliases.value = InboundAliasTable{};
		}

		if constexpr (outboundAliasesBuilt) {
			outboundAliases.value = OutboundAliasTable{};
		}

		keepAliveSeconds = options.keepAliveSeconds;
		connectionCleanSession = options.cleanSession;
		// Under MQTT 5.0 the flag of a close is the Session Expiry Interval: the session ends with the connection when it is 0 (MQTT-3.1.2-23, section
		// 4.1). Clean Start (options.cleanSession) decides only what Connect does with the held session.
		if constexpr (version5) {
			connectionCleanSession = options.properties.sessionExpiryIntervalSeconds == 0U;
		}
		// A kept session belongs to the server and the identity that made it. A Connect with Clean Session 0 to another server, or with another
		// Client Identifier or User Name, does not resume it: its messages would go to a server or an identity that never had them. The store
		// keeps the identity key, so a store that survives a reboot keeps it too.
		bool otherIdentity = false;
		uint32 identityKey = 0U;
		if constexpr (SessionStoreType::keepsSession) {
			identityKey = SessionKey(host, port, options.clientIdentifier, options.userName);
			otherIdentity = identityKey != sessionStore.GetIdentity();
		}

		if (options.cleanSession || otherIdentity) {
			DiscardSession(automatic);
		}

		if constexpr (SessionStoreType::keepsSession) {
			sessionStore.SetIdentity(identityKey);
		}

		status = SendConnectVersion5(options);
		if (status != ResultStatus::ok) {
			return status;
		}

		bool sessionPresent = false;
		bool assigned = false;
		status = WaitForConnectAcknowledgeVersion5(options.cleanSession, options.timeoutMs, sessionPresent, assigned);
		if (status != ResultStatus::ok) {
			return status;
		}

		// The server assigned a Client Identifier (MQTT 5.0 section 3.2.2.3.7): the session and the reconnect use that one from now on.
		if constexpr (version5) {
			if (assigned) {
				NoteAssignedIdentifier(host, port, options.userName);
			}
		}

		status = ResumeSession(options.cleanSession, sessionPresent, automatic);
		if constexpr (reconnectBuilt) {
			if constexpr (subscriptionCount > 0U) {
				if (status == ResultStatus::ok && !sessionPresent) {
					status = ResubscribeAll(options.timeoutMs);
				}
			}

			if (status == ResultStatus::ok) {
				reconnection.wanted = true;
			}

			NotifyConnection(ConnectionEvent::Connected, status);
		}

		return status;
	}


	// One automatic attempt, made by PollReconnect when its time has come. The Attempt event comes first, and a handler that called Disconnect
	// ends the attempt without one. A successful attempt resets the delay to its first value. A failed one doubles the delay, up to the maximum,
	// and schedules the next attempt after it. The backoff is the client's policy: MQTT 3.1.1 gives no delay for a reconnect.
	ResultStatus AttemptReconnect() requires reconnectBuilt {
		NotifyConnection(ConnectionEvent::Attempt, ResultStatus::noConnection);
		if (!reconnection.wanted) {
			return ResultStatus::noConnection;
		}

		ResultStatus status = ConnectTo(reconnection.host, reconnection.port, reconnection.options, true);
		if (status == ResultStatus::ok) {
			reconnection.nextDelayMs = reconnectInitialDelayMs;
			return status;
		}

		reconnection.nextDelayMs = DoubledDelay(reconnection.nextDelayMs);
		ScheduleAttempt();
		return status;
	}


	// The waiting part of Poll while the client is not connected and the reconnect module is wanted. It waits until the next attempt is due or
	// timeoutMs has passed, whichever is first, and makes the attempt when its time has come. Each wait is the time left to the nearer of the two,
	// and it is at least 1 ms, so the loop does not spin. The clock is wrap-safe (Ticks.h). It returns noConnection when timeoutMs passes first, and
	// the status of the attempt otherwise. The attempt is a blocking Connect with the kept options, so it can take their timeoutMs longer.
	ResultStatus PollReconnect(uint32 timeoutMs) requires reconnectBuilt {
		uint32 since = Now();
		while (true) {
			uint32 now = Now();
			if (Ticks::Reached(now, reconnection.nextAttemptMs)) {
				return AttemptReconnect();
			}

			if (Ticks::Elapsed(now, since, timeoutMs)) {
				return ResultStatus::noConnection;
			}

			uint32 untilAttemptMs = reconnection.nextAttemptMs - now;
			uint32 untilPollMs = timeoutMs - (now - since);
			System::DelayMs(std::min(untilAttemptMs, untilPollMs));
		}
	}


	// Sets the next attempt to fall the current delay after the current clock time.
	void ScheduleAttempt() requires reconnectBuilt {
		reconnection.nextAttemptMs = Now() + reconnection.nextDelayMs;
	}


	// The delay after a failed attempt: twice the given one, or the maximum when twice would pass it.
	uint32 DoubledDelay(uint32 delayMs) const {
		return delayMs > reconnectMaximumDelayMs / 2U ? reconnectMaximumDelayMs : delayMs * 2U;
	}


	// Calls the connection handler with an event and its status. It runs as the message handlers do (see HandlePublish): dispatching is set for the
	// call, so Subscribe, Unsubscribe, Poll, Connect and Flush return busy, and Publish and Disconnect are allowed. The previous value is restored.
	void NotifyConnection(ConnectionEvent event, ResultStatus status) requires reconnectBuilt {
		if (!connectionHandler.handler) {
			return;
		}

		bool previous = dispatching;
		dispatching = true;
		ConnectionHandlerType handler = connectionHandler.handler;
		handler(event, status);
		dispatching = previous;
	}


	// Whether the reconnect module wants the connection back: true from a successful Connect until Disconnect. With the module off it is false.
	bool ReconnectWanted() const {
		if constexpr (reconnectBuilt) {
			return reconnection.wanted;
		}

		return false;
	}


	// Encodes the SUBSCRIBE of one filter at one quality into the send buffer, and returns its length (MQTT 3.1.1 section 3.8). The packet is sent
	// by SendSubscribe, after the slot is stored.
	ResultStatus EncodeSubscribe(uint16 identifier, std::string_view filter, QualityOfService quality, std::size_t& length) {
		if constexpr (version5) {
			return EncodeSubscribeVersion5(identifier, filter, quality, SubscribeOptions{}, length);
		}

		std::array<Subscription, 1> entries{ Subscription{ filter, quality } };
		SubscribePacket packet{ identifier, SubscriptionList(std::span<const Subscription>(entries)) };
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(version, writer);
		length = writer.GetSize();
		return status;
	}


	// Encodes the SUBSCRIBE of MQTT 5.0 for one filter at one quality with the options (section 3.8.2 and section 3.8.3) into the send buffer, and returns its
	// length. A SUBSCRIBE larger than the server's Maximum Packet Size is not sent, and nothing is stored for it (MQTT-3.2.2-15).
	ResultStatus EncodeSubscribeVersion5(uint16 identifier, std::string_view filter, QualityOfService quality, const SubscribeOptions& options,
		std::size_t& length) requires version5 {
		Version5::Subscription entry5;
		entry5.filter = filter;
		entry5.options.maximumQualityOfService = quality;
		entry5.options.noLocal = options.noLocal;
		entry5.options.retainAsPublished = options.retainAsPublished;
		entry5.options.retainHandling = options.retainHandling;
		std::array<Version5::Subscription, 1> entries5{ entry5 };
		Version5::SubscribePacket packet5;
		packet5.packetIdentifier = identifier;
		packet5.subscriptionIdentifier = options.subscriptionIdentifier;
		packet5.userPropertyPairs = options.userProperties;
		packet5.subscriptions = Version5::SubscriptionList(std::span<const Version5::Subscription>(entries5));
		Writer writer5{ std::span<uint8>(sendBuffer) };
		ResultStatus status5 = packet5.Encode(writer5);
		length = writer5.GetSize();
		if (status5 != ResultStatus::ok) {
			return status5;
		}

		return CheckServerPacketSize(length);
	}


	// The checks of the SUBSCRIBE options that the server's limits and the spec give before anything is sent (see Subscribe with options). The
	// Subscription Identifier is checked for its range, and then for the server's Subscription Identifiers Available (section 3.2.2.3.12).
	ResultStatus CheckSubscribeOptions(std::string_view filter, const SubscribeOptions& options) requires version5 && subscriptionsBuilt {
		if (options.subscriptionIdentifier.has_value()) {
			if (*options.subscriptionIdentifier == 0U || *options.subscriptionIdentifier > MaxVariableByteInteger) {
				return ResultStatus::invalidParameter;
			}

			if (!serverLimits.value.subscriptionIdentifiersAvailable) {
				return ResultStatus::notSupported;
			}
		}

		if (static_cast<uint8>(options.retainHandling) > static_cast<uint8>(Version5::RetainHandling::DoNotSend)) {
			return ResultStatus::invalidParameter;
		}

		// MQTT-3.8.3-4: No Local is a Protocol Error on a Shared Subscription.
		if (options.noLocal) {
			Result<std::optional<Version5::SharedSubscriptionFilter>> shared = Version5::ParseSharedSubscriptionFilter(filter);
			if (shared.IsOk() && shared.Value().has_value()) {
				return ResultStatus::invalidParameter;
			}
		}

		if (!Version5::AreStringPairsValid(options.userProperties)) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// Sends the SUBSCRIBE that EncodeSubscribe put in the send buffer, and waits for its SUBACK as Subscribe does (sections 3.8.4 and 3.9.3). A return
	// code of 0x80 frees the slot and returns nack. A grant above the requested quality closes the connection with protocolError.
	ResultStatus SendSubscribe(SlotType& slot, QualityOfService quality, uint16 identifier, std::size_t length, uint32 timeoutMs) requires subscriptionsBuilt {
		ResultStatus status = Send(std::span<const uint8>(sendBuffer.data(), length));
		if (status != ResultStatus::ok) {
			return status;
		}

		status = WaitForAcknowledgement(PacketType::SubscribeAcknowledge, identifier, timeoutMs);
		if (status != ResultStatus::ok) {
			return status;
		}

		// Under MQTT 5.0 a Reason Code of 0x80 or above is a refusal, as 0x80 is in 3.1.1 (section 3.9.3), so the slot is freed the same way.
		if constexpr (version5) {
			if (subscriptions.pending.returnCode >= 0x80U) {
				slot.active = false;
				return ResultStatus::nack;
			}
		}

		SubscribeReturnCode code = static_cast<SubscribeReturnCode>(subscriptions.pending.returnCode);
		if (code == SubscribeReturnCode::Failure) {
			slot.active = false;
			return ResultStatus::nack;
		}

		if (static_cast<uint8>(code) > static_cast<uint8>(quality)) {
			return CloseConnection(ResultStatus::protocolError);
		}

		return ResultStatus::ok;
	}


	// The resubscribe of the reconnect module, after a connection to a server with no session (MQTT 3.1.1 section 3.2.2.2): one SUBSCRIBE for each
	// active slot, at the quality the slot asked for, each awaited as Subscribe awaits it. A slot the server refuses (0x80) is freed and the loop goes
	// on. A write or a wait that fails stops the loop and returns its error, which has closed the connection.
	ResultStatus ResubscribeAll(uint32 timeoutMs) requires reconnectBuilt && subscriptionsBuilt {
		if constexpr (version5) {
			return ResubscribeAllVersion5(timeoutMs);
		}

		for (SlotType& slot : subscriptions.slots) {
			if (!slot.active) {
				continue;
			}

			uint16 identifier = TakePacketIdentifier();
			std::size_t length = 0U;
			ResultStatus status = EncodeSubscribe(identifier, slot.Filter(), slot.requested.quality, length);
			if (status != ResultStatus::ok) {
				return CloseConnection(status);
			}

			status = SendSubscribe(slot, slot.requested.quality, identifier, length, timeoutMs);
			if (status == ResultStatus::nack) {
				continue;
			}

			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// The resubscribe of MQTT 5.0: the same loop as ResubscribeAll, with each slot's kept options (the SUBSCRIBE carries the No Local, the Retain As
	// Published, the Retain Handling, the Subscription Identifier and the User Properties that the slot was subscribed with).
	ResultStatus ResubscribeAllVersion5(uint32 timeoutMs) requires reconnectBuilt && subscriptionsBuilt && version5 {
		for (SlotType& slot : subscriptions.slots) {
			if (!slot.active) {
				continue;
			}

			uint16 identifier = TakePacketIdentifier();
			std::size_t length = 0U;
			ResultStatus status = EncodeSubscribeVersion5(identifier, slot.Filter(), slot.requested.quality, slot.requested.options, length);
			if (status != ResultStatus::ok) {
				return CloseConnection(status);
			}

			status = SendSubscribe(slot, slot.requested.quality, identifier, length, timeoutMs);
			if (status == ResultStatus::nack) {
				continue;
			}

			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// The time of the clock. Every time check takes the wrap-safe difference of two of its values (Ticks.h).
	static uint32 Now() {
		return clockFunction();
	}


	// The Keep Alive in milliseconds (MQTT 3.1.2.10). The seconds fit in 16 bits, so the product fits in 32.
	uint32 GetKeepAliveMs() const {
		return static_cast<uint32>(keepAliveSeconds) * 1000U;
	}


	// The CONNECT of MQTT 5.0 (section 3.1.2.11). Clean Start is cleanSession. The Session Expiry Interval, Request Problem Information and Request Response
	// Information are written only when they differ from their defaults, since the spec gives the defaults when they are absent. Receive Maximum is the
	// capacity of the inbound QoS 2 table, or else the outbound in-flight count, and it is left out when QoS is not built. Maximum Packet Size is the
	// receive buffer, and Topic Alias Maximum is the inbound count of TopicAliases(), left out when the inbound table is not built (MQTT 5.0 section 3.1.2.11.5).
	ResultStatus SendConnectVersion5(const ConnectOptions& options) requires version5 {
		Version5::ConnectPacket packet;
		packet.cleanStart = options.cleanSession;
		packet.keepAliveSeconds = options.keepAliveSeconds;
		packet.clientIdentifier = options.clientIdentifier;
		packet.userName = options.userName;
		packet.password = options.password;
		if (options.properties.sessionExpiryIntervalSeconds != 0U) {
			packet.sessionExpiryInterval = options.properties.sessionExpiryIntervalSeconds;
		}

		if (!options.properties.requestProblemInformation) {
			packet.requestProblemInformation = false;
		}

		if (options.properties.requestResponseInformation) {
			packet.requestResponseInformation = true;
		}

		// The inbound QoS 2 table is the Receive Maximum, the store's own inboundCapacity when it has one (MQTT 5.0 section 3.1.2.11.3).
		if constexpr (qualityTwoBuilt) {
			if constexpr (requires { SessionStoreType::inboundCapacity; }) {
				packet.receiveMaximum = static_cast<uint16>(SessionStoreType::inboundCapacity);
			} else {
				packet.receiveMaximum = static_cast<uint16>(inboundCount);
			}
		} else if constexpr (qualityOneBuilt) {
			packet.receiveMaximum = static_cast<uint16>(inFlightCount);
		}

		packet.maximumPacketSize = static_cast<uint32>(maxPacketSize);
		if constexpr (inboundAliasesBuilt) {
			packet.topicAliasMaximum = static_cast<uint16>(topicAliasInboundCount);
		}

		packet.userPropertyPairs = options.properties.userProperties;
		if (options.will.has_value()) {
			packet.will = ToVersion5Will(*options.will);
		}

		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(writer);
		if (status != ResultStatus::ok) {
			transport.Close();
			return status;
		}

		return Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
	}


	// The Will of a 5.0 client, as the CONNECT carries it: the Will and its Will Properties (MQTT 5.0 sections 3.1.2.5 and 3.1.3.2).
	static Version5::WillMessage ToVersion5Will(const Version5::WillWithProperties& will) requires version5 {
		Version5::WillMessage message;
		message.topic = will.topic;
		message.message = will.message;
		message.quality = will.quality;
		message.retain = will.retain;
		message.willDelayInterval = will.properties.willDelayInterval;
		message.payloadFormatIndicator = will.properties.payloadFormatIndicator;
		message.messageExpiryInterval = will.properties.messageExpiryInterval;
		message.contentType = will.properties.contentType;
		message.responseTopic = will.properties.responseTopic;
		message.correlationData = will.properties.correlationData;
		message.userPropertyPairs = will.properties.userPropertyPairs;
		return message;
	}


	// The CONNACK of MQTT 5.0 (section 3.2.2). The packet is decoded and the assigned Client Identifier is copied into the client's buffer before the
	// receiver is released, since the identifier is a view into the receive buffer. A refused connection closes the transport, with the status of its
	// Reason Code (ReasonStatus), and the Reason Code is kept (GetLastReasonCode). A Session Present with Clean Start 1 breaks MQTT-3.2.2-2. A Client
	// Identifier longer than the builder's AssignedIdentifierLength is refused with a DISCONNECT of 0x80 and bufferOverflow. On an accepted CONNACK the
	// server's limits are copied (MQTT 5.0 section 3.2.2.3), and a Server Keep Alive replaces the Keep Alive (MQTT-3.2.2-21).
	ResultStatus ReadConnectAcknowledgeVersion5(bool cleanStart, bool& sessionPresent, bool& assigned) requires version5 {
		const Packet& packet = receiver.GetPacket();
		if (packet.header.type != PacketType::ConnectAcknowledge) {
			return CloseConnection(ResultStatus::protocolError);
		}

		Result<Version5::ConnectAcknowledgePacket> decoded = Version5::ConnectAcknowledgePacket::Decode(packet.header.flags, packet.body);
		if (decoded.IsErr()) {
			receiver.Release();
			return CloseConnection(decoded.Error());
		}

		Version5::ConnectAcknowledgePacket acknowledge = decoded.Value();
		bool identifierTooLong = false;
		if (acknowledge.assignedClientIdentifier.has_value()) {
			std::string_view identifier = *acknowledge.assignedClientIdentifier;
			if (identifier.size() > assignedIdentifierLength) {
				identifierTooLong = true;
			} else {
				CopyAssignedIdentifier(identifier);
			}
		}

		receiver.Release();
		if (cleanStart && acknowledge.sessionPresent) {
			return CloseConnection(ResultStatus::protocolError);
		}

		lastReasonCode.value = acknowledge.reasonCode;
		if (acknowledge.reasonCode != Version5::ReasonCode::Success) {
			return CloseConnection(ReasonStatus(static_cast<uint8>(acknowledge.reasonCode)));
		}

		if (identifierTooLong) {
			SendDisconnectPacket(Version5::ReasonCode::UnspecifiedError);
			return CloseConnection(ResultStatus::bufferOverflow);
		}

		serverLimits.value = ServerLimits{};
		if (acknowledge.receiveMaximum.has_value()) {
			serverLimits.value.receiveMaximum = *acknowledge.receiveMaximum;
		}

		if (acknowledge.maximumQualityOfService.has_value()) {
			serverLimits.value.maximumQualityOfService = *acknowledge.maximumQualityOfService;
		}

		if (acknowledge.retainAvailable.has_value()) {
			serverLimits.value.retainAvailable = *acknowledge.retainAvailable;
		}

		serverLimits.value.maximumPacketSize = acknowledge.maximumPacketSize;
		if (acknowledge.topicAliasMaximum.has_value()) {
			serverLimits.value.topicAliasMaximum = *acknowledge.topicAliasMaximum;
		}

		if (acknowledge.wildcardSubscriptionAvailable.has_value()) {
			serverLimits.value.wildcardSubscriptionAvailable = *acknowledge.wildcardSubscriptionAvailable;
		}

		if (acknowledge.subscriptionIdentifiersAvailable.has_value()) {
			serverLimits.value.subscriptionIdentifiersAvailable = *acknowledge.subscriptionIdentifiersAvailable;
		}

		if (acknowledge.sharedSubscriptionAvailable.has_value()) {
			serverLimits.value.sharedSubscriptionAvailable = *acknowledge.sharedSubscriptionAvailable;
		}

		serverLimits.value.serverKeepAliveSeconds = acknowledge.serverKeepAliveSeconds;
		if (acknowledge.serverKeepAliveSeconds.has_value()) {
			keepAliveSeconds = *acknowledge.serverKeepAliveSeconds;
		}

		sessionPresent = acknowledge.sessionPresent;
		assigned = acknowledge.assignedClientIdentifier.has_value();
		connected = true;
		return ResultStatus::ok;
	}


	// Copies the Client Identifier that the server assigned into the buffer of the builder's size. The caller has checked the length.
	void CopyAssignedIdentifier(std::string_view identifier) requires version5 {
		for (std::size_t index = 0U; index < identifier.size(); index++) {
			assignedIdentifier.value.bytes[index] = identifier[index];
		}

		assignedIdentifier.value.size = identifier.size();
	}


	// After a CONNECT with an empty or a new Client Identifier, the server assigned one: the session identity and the reconnect use the assigned one
	// (MQTT 5.0 section 3.2.2.3.7). The identity is the one a later Connect with that identifier computes, so the session resumes.
	void NoteAssignedIdentifier(const char* host, uint16 port, std::optional<std::string_view> userName) requires version5 {
		std::string_view identifier(assignedIdentifier.value.bytes.data(), assignedIdentifier.value.size);
		if constexpr (SessionStoreType::keepsSession) {
			sessionStore.SetIdentity(SessionKey(host, port, identifier, userName));
		}

		if constexpr (reconnectBuilt) {
			reconnection.options.clientIdentifier = identifier;
		}
	}


	// The server's limits that a client enforces on what it sends (MQTT 5.0 sections 3.2.2.3 and 4.9). Each one returns its refusal, with nothing
	// sent, and ok otherwise. A Publish whose quality or retain the server refuses returns notSupported (MQTT-3.2.2-11, MQTT-3.2.2-14).
	ResultStatus CheckServerQuality(QualityOfService quality) requires version5 {
		if (static_cast<uint8>(quality) > static_cast<uint8>(serverLimits.value.maximumQualityOfService)) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
	}


	ResultStatus CheckServerRetain(bool retain) requires version5 {
		if (retain && !serverLimits.value.retainAvailable) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
	}


	// A packet of packetSize bytes, fixed header included, that is larger than the server's Maximum Packet Size is not sent (MQTT-3.2.2-15): the call
	// returns bufferOverflow. Without a Maximum Packet Size from the server there is no limit.
	ResultStatus CheckServerPacketSize(std::size_t packetSize) requires version5 {
		if (serverLimits.value.maximumPacketSize.has_value() && packetSize > static_cast<std::size_t>(*serverLimits.value.maximumPacketSize)) {
			return ResultStatus::bufferOverflow;
		}

		return ResultStatus::ok;
	}


	// The window of QoS 1 and QoS 2 PUBLISH packets in flight (MQTT 5.0 section 4.9 and MQTT-3.3.4-7): the entries in flight may not reach the smaller of
	// the builder's inFlight count and the server's Receive Maximum. A PUBLISH past it returns filled, as a full table does, and nothing is sent.
	ResultStatus CheckInFlightWindow() requires version5 {
		if constexpr (qualityOneBuilt) {
			std::size_t window = std::min(inFlightCount, static_cast<std::size_t>(serverLimits.value.receiveMaximum));
			if (sessionStore.GetOutboundCount() >= window) {
				return ResultStatus::filled;
			}
		}

		return ResultStatus::ok;
	}


	// A SUBSCRIBE whose filter is a wildcard the server does not support, or a shared subscription it does not support, returns notSupported before
	// anything is sent (MQTT 5.0 sections 3.2.2.3.11 and 3.2.2.3.13).
	ResultStatus CheckFilter(std::string_view filter) requires version5 && subscriptionsBuilt {
		if (!serverLimits.value.wildcardSubscriptionAvailable && HasWildcard(filter)) {
			return ResultStatus::notSupported;
		}

		Result<std::optional<Version5::SharedSubscriptionFilter>> shared = Version5::ParseSharedSubscriptionFilter(filter);
		if (shared.IsOk() && shared.Value().has_value() && !serverLimits.value.sharedSubscriptionAvailable) {
			return ResultStatus::notSupported;
		}

		return ResultStatus::ok;
	}


	// True when a Topic Filter has a wildcard, '+' or '#' (MQTT 3.1.1 section 4.7.1). A shared subscription's share name has none either, so the
	// whole filter is scanned.
	static bool HasWildcard(std::string_view filter) {
		for (char character : filter) {
			if (character == '+' || character == '#') {
				return true;
			}
		}

		return false;
	}


	// A Reason Code of 0x80 or above is a refusal (MQTT 5.0 section 2.2.1). The delivery handler gets nack for it, and ok otherwise.
	static bool IsFailureReason(Version5::ReasonCode reason) {
		return static_cast<uint8>(reason) >= 0x80U;
	}


	static ResultStatus DeliveryStatus(Version5::ReasonCode reason) {
		if (IsFailureReason(reason)) {
			return ResultStatus::nack;
		}

		return ResultStatus::ok;
	}


	// The status of a Reason Code that refuses or ends a connection or a request, as the client reports it (MQTT 5.0 sections 3.2.2.2, 3.14.2.1 and the
	// codes of each packet). A CONNACK refusal and a server DISCONNECT use it. The mapping keeps the 3.1.1 statuses where the codes have them:
	//   0x00                                  ok (Success)
	//   0x81 Malformed Packet                 invalidData
	//   0x82 Protocol Error, 0x93 Receive Maximum exceeded, and any reserved code  protocolError
	//   0x84 Unsupported Protocol Version, 0x9A Retain not supported, 0x9B QoS not supported, 0x9E Shared Subscriptions not supported,
	//        0xA1 Subscription Identifiers not supported, 0xA2 Wildcard Subscriptions not supported  notSupported
	//   0x85 Client Identifier not valid, 0x8F Topic Filter invalid, 0x90 Topic Name invalid, 0x91 and 0x92 Packet Identifier in use or not found,
	//        0x94 Topic Alias invalid  invalidParameter
	//   0x86 Bad User Name or Password, 0x8C Bad Authentication Method  authenticationFailed
	//   0x87 Not authorized, 0x8A Banned  authorizationFailed
	//   0x95 Packet too large  bufferOverflow
	//   0x99 Payload Format Invalid  invalidData
	//   the server's conditions (0x80, 0x83, 0x88, 0x89, 0x8B, 0x8D, 0x8E, 0x96, 0x97, 0x98, 0x9C, 0x9D, 0x9F, 0xA0)  serviceUnavailable
	static ResultStatus ReasonStatus(uint8 value) {
		switch (value) {
			case 0x00U:
				return ResultStatus::ok;

			case 0x81U:
			case 0x99U:
				return ResultStatus::invalidData;

			case 0x84U:
			case 0x9AU:
			case 0x9BU:
			case 0x9EU:
			case 0xA1U:
			case 0xA2U:
				return ResultStatus::notSupported;

			case 0x85U:
			case 0x8FU:
			case 0x90U:
			case 0x91U:
			case 0x92U:
			case 0x94U:
				return ResultStatus::invalidParameter;

			case 0x86U:
			case 0x8CU:
				return ResultStatus::authenticationFailed;

			case 0x87U:
			case 0x8AU:
				return ResultStatus::authorizationFailed;

			case 0x95U:
				return ResultStatus::bufferOverflow;

			case 0x80U:
			case 0x83U:
			case 0x88U:
			case 0x89U:
			case 0x8BU:
			case 0x8DU:
			case 0x8EU:
			case 0x96U:
			case 0x97U:
			case 0x98U:
			case 0x9CU:
			case 0x9DU:
			case 0x9FU:
			case 0xA0U:
				return ResultStatus::serviceUnavailable;

			default:
				return ResultStatus::protocolError;
		}
	}


	// Sends one DISCONNECT with a reason code (MQTT 5.0 section 3.14), and does not close the connection: the caller's close does. A failed write is
	// left to that close.
	void SendDisconnectPacket(Version5::ReasonCode reason) requires version5 {
		Version5::DisconnectPacket packet;
		packet.reasonCode = reason;
		Writer writer{ std::span<uint8>(sendBuffer) };
		if (packet.Encode(writer) == ResultStatus::ok) {
			static_cast<void>(Transmit(std::span<const uint8>(sendBuffer.data(), writer.GetSize())));
		}
	}


	// The DISCONNECT that a close sends for a protocol error, before the connection closes (MQTT 5.0 section 4.13: MQTT-4.13.1-1 closes the network
	// connection, and MQTT-4.13.2-1 is the DISCONNECT that the error sends). A Malformed Packet (invalidData) sends 0x81, and a Protocol Error (protocolError)
	// sends 0x82. Any other reason sends nothing.
	void SendDisconnectFor(ResultStatus reason) requires version5 {
		if (reason == ResultStatus::invalidData) {
			SendDisconnectPacket(Version5::ReasonCode::MalformedPacket);
		} else if (reason == ResultStatus::protocolError) {
			SendDisconnectPacket(Version5::ReasonCode::ProtocolError);
		}
	}


	// Writes the DISCONNECT of Disconnect(reason) and returns its status. A DISCONNECT larger than the server's Maximum Packet Size is not written, and
	// the call returns bufferOverflow.
	ResultStatus WriteDisconnectVersion5(Version5::ReasonCode reason) requires version5 {
		Version5::DisconnectPacket packet;
		packet.reasonCode = reason;
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.Encode(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CheckServerPacketSize(writer.GetSize());
		if (status != ResultStatus::ok) {
			return status;
		}

		return transport.Write(std::span<const uint8>(sendBuffer.data(), writer.GetSize()), writeTimeoutMs);
	}


	// Publishes at QoS 0 under MQTT 5.0: the retain check, the head with its properties, the server's size limit (MQTT-3.2.2-15), then the payload. The
	// payload is written from the caller's span after the head, so it is not bounded by MaxPacketSize, as the 3.1.1 Publish is not. A failed write closes
	// the connection in Send, as the 3.1.1 Publish does.
	ResultStatus PublishVersion5(std::string_view topic, std::span<const uint8> payload, bool retain, const PublishProperties& properties) requires version5 {
		if constexpr (outboundAliasesBuilt) {
			return PublishVersion5WithAliases(topic, payload, retain, properties);
		}

		ResultStatus status = CheckServerRetain(retain);
		if (status != ResultStatus::ok) {
			return status;
		}

		Version5::PublishPacket packet = MakeVersion5Publish(topic, payload, retain, QualityOfService::AtMostOnce, 0U, properties);
		Writer writer{ std::span<uint8>(sendBuffer) };
		status = packet.EncodeHead(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		status = CheckServerPacketSize(writer.GetSize() + payload.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok || payload.empty()) {
			return status;
		}

		return Send(payload);
	}


	// The DISCONNECT of the server under MQTT 5.0 (section 3.14). Its Reason Code is kept, and the connection closes, without an answer: the client
	// does not send a DISCONNECT in reply. A close of a connection that was up is a loss for the reconnect module, and a normal close (0x00) ends with
	// noConnection. A DISCONNECT that does not decode closes the connection with the decoder's error.
	ResultStatus HandlePeerDisconnect(const Packet& packet) requires version5 {
		Result<Version5::DisconnectPacket> disconnect = Version5::DisconnectPacket::Decode(packet.header.flags, packet.body);
		if (disconnect.IsErr()) {
			serverDisconnecting.value = true;
			return CloseConnection(disconnect.Error());
		}

		lastReasonCode.value = disconnect.Value().reasonCode;
		serverDisconnecting.value = true;
		if (disconnect.Value().reasonCode == Version5::ReasonCode::NormalDisconnection) {
			return CloseConnection(ResultStatus::noConnection);
		}

		return CloseConnection(ReasonStatus(static_cast<uint8>(disconnect.Value().reasonCode)));
	}


	// The SUBACK or UNSUBACK that a wait awaits, under MQTT 5.0. A SUBACK has one Reason Code for the one filter (MQTT 5.0 section 3.9.3), and it is kept
	// in lastReasonCode. The checks are those of the 3.1.1 acknowledgement.
	ResultStatus HandleAcknowledgementVersion5(const Packet& packet) requires version5 && subscriptionsBuilt {
		if (!subscriptions.pending.waiting || packet.header.type != subscriptions.pending.type) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (packet.header.type == PacketType::SubscribeAcknowledge) {
			Result<Version5::SubscribeAcknowledgePacket> acknowledge = Version5::SubscribeAcknowledgePacket::Decode(packet.header.flags, packet.body);
			if (acknowledge.IsErr()) {
				return CloseConnection(acknowledge.Error());
			}

			if (acknowledge.Value().packetIdentifier != subscriptions.pending.packetIdentifier) {
				return CloseConnection(ResultStatus::protocolError);
			}

			if (acknowledge.Value().reasonCodes.size() != 1U) {
				return CloseConnection(ResultStatus::protocolError);
			}

			subscriptions.pending.returnCode = acknowledge.Value().reasonCodes[0];
			lastReasonCode.value = static_cast<Version5::ReasonCode>(acknowledge.Value().reasonCodes[0]);
		} else {
			Result<Version5::UnsubscribeAcknowledgePacket> acknowledge = Version5::UnsubscribeAcknowledgePacket::Decode(packet.header.flags, packet.body);
			if (acknowledge.IsErr()) {
				return CloseConnection(acknowledge.Error());
			}

			if (acknowledge.Value().packetIdentifier != subscriptions.pending.packetIdentifier) {
				return CloseConnection(ResultStatus::protocolError);
			}

			// One Reason Code for the one Topic Filter sent (MQTT-3.11.3-1), kept for UnsubscribeVersion5.
			if (acknowledge.Value().reasonCodes.size() != 1U) {
				return CloseConnection(ResultStatus::protocolError);
			}

			subscriptions.pending.returnCode = acknowledge.Value().reasonCodes[0];
			lastReasonCode.value = static_cast<Version5::ReasonCode>(acknowledge.Value().reasonCodes[0]);
		}

		subscriptions.pending.arrived = true;
		return ResultStatus::ok;
	}


	// The PUBACK of a QoS 1 PUBLISH under MQTT 5.0 (section 3.4). The 3.1.1 rules hold. A Reason Code of 0x80 or above ends the entry too, and the delivery
	// handler gets nack (the message was refused, section 4.3.2).
	ResultStatus HandlePublishAcknowledgeVersion5(const Packet& packet) requires version5 {
		Result<Version5::PublishResponsePacket> acknowledge = Version5::PublishResponsePacket::Decode(packet.header.type, packet.header.flags, packet.body);
		if (acknowledge.IsErr()) {
			return CloseConnection(acknowledge.Error());
		}

		uint16 identifier = acknowledge.Value().packetIdentifier;
		lastReasonCode.value = acknowledge.Value().reasonCode;
		std::optional<OutboundState> state = sessionStore.GetOutboundState(identifier);
		if (!state.has_value()) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if constexpr (qualityTwoBuilt) {
			if (*state != OutboundState::AwaitingAcknowledge) {
				return CloseConnection(ResultStatus::protocolError);
			}
		}

		sessionStore.RemoveOutbound(identifier);
		NotifyDelivery(identifier, DeliveryStatus(acknowledge.Value().reasonCode));
		return ResultStatus::ok;
	}


	// The PUBREC of a QoS 2 PUBLISH under MQTT 5.0 (sections 3.5 and 4.3.3). A Reason Code of 0x80 or above ends the exchange: the entry is freed, the
	// delivery handler gets nack, and no PUBREL is sent. Otherwise the 3.1.1 steps follow, with the PUBREL.
	ResultStatus HandlePublishReceivedVersion5(const Packet& packet) requires version5 {
		Result<Version5::PublishResponsePacket> received = Version5::PublishResponsePacket::Decode(packet.header.type, packet.header.flags, packet.body);
		if (received.IsErr()) {
			return CloseConnection(received.Error());
		}

		uint16 identifier = received.Value().packetIdentifier;
		lastReasonCode.value = received.Value().reasonCode;
		std::optional<OutboundState> state = sessionStore.GetOutboundState(identifier);
		if (!state.has_value()) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (*state != OutboundState::AwaitingReceived) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (IsFailureReason(received.Value().reasonCode)) {
			sessionStore.RemoveOutbound(identifier);
			NotifyDelivery(identifier, ResultStatus::nack);
			return ResultStatus::ok;
		}

		sessionStore.SetOutboundState(identifier, OutboundState::AwaitingComplete);
		return SendPublishResponse(PacketType::PublishRelease, identifier);
	}


	// The PUBCOMP of a QoS 2 PUBLISH under MQTT 5.0 (sections 3.7 and 4.3.3). The 3.1.1 rules hold, and a Reason Code of 0x80 or above is reported to the
	// delivery handler as nack. The entry is freed either way.
	ResultStatus HandlePublishCompleteVersion5(const Packet& packet) requires version5 {
		Result<Version5::PublishResponsePacket> complete = Version5::PublishResponsePacket::Decode(packet.header.type, packet.header.flags, packet.body);
		if (complete.IsErr()) {
			return CloseConnection(complete.Error());
		}

		uint16 identifier = complete.Value().packetIdentifier;
		lastReasonCode.value = complete.Value().reasonCode;
		std::optional<OutboundState> state = sessionStore.GetOutboundState(identifier);
		if (!state.has_value()) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (*state != OutboundState::AwaitingComplete) {
			return CloseConnection(ResultStatus::protocolError);
		}

		sessionStore.RemoveOutbound(identifier);
		NotifyDelivery(identifier, DeliveryStatus(complete.Value().reasonCode));
		return ResultStatus::ok;
	}

	// Writes bytes within writeTimeoutMs, and keeps the time of the last write. It does not close the connection on a failure: the caller does.
	ResultStatus Transmit(std::span<const uint8> bytes) {
		ResultStatus status = transport.Write(bytes, writeTimeoutMs);
		if (status == ResultStatus::ok) {
			lastSendMs = Now();
		}

		return status;
	}


	// Writes bytes within writeTimeoutMs. A failure closes the connection and returns the error. A success is the time of the last write.
	ResultStatus Send(std::span<const uint8> bytes) {
		ResultStatus status = Transmit(bytes);
		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		return ResultStatus::ok;
	}


	// Closes the transport, drops the connection state and the receive buffer, and returns the reason. Every path that ends the connection goes
	// through it. What survives the close depends on the Clean Session flag of the connection (connectionCleanSession), as MQTT 3.1.1 section
	// 3.1.2.4 gives it: with Clean Session 1 the server discards the session (MQTT-3.1.2-6), and with Clean Session 0 it keeps the session
	// (MQTT-3.1.2-4, MQTT-3.1.2-5), so the client keeps the same state.
	//
	// The subscriptions: with Clean Session 0 they are kept, with the acknowledgement that a call awaited dropped (SubscriptionTable::ClearPending),
	// and with Clean Session 1 they are cleared. The server keeps the subscriptions of a session, so the kept slots match the server's.
	//
	// The session store (ClientSessionStore.h, rule 7). A store that keeps the session keeps its state with Clean Session 0. Otherwise the
	// outbound entries still in flight are reported with noConnection and freed (ReportInFlight), because no PUBACK or PUBCOMP can come on a
	// closed connection, and the store is cleared, the inbound identifiers too: a PUBLISH that the server sends after a reconnect is then a new
	// message (MQTT 3.1.1 section 4.1). The default store does not keep the session, so with Clean Session 0 it reports and clears too.
	// The sendDisconnect flag is false when the close answers a DISCONNECT of the server, which is not answered (MQTT 5.0). Under MQTT 5.0 a close of
	// a connection that is up first sends the DISCONNECT of a protocol error (SendDisconnectFor), so the server learns the reason (MQTT-4.13.2-1).
	ResultStatus CloseConnection(ResultStatus reason) {
		if constexpr (version5) {
			if (connected && !serverDisconnecting.value) {
				SendDisconnectFor(reason);
			}

			serverDisconnecting.value = false;
		}

		// A close while the reconnect module wants the connection is kept for the attempts: the subscriptions stay, whatever the Clean Session flag,
		// so the resubscribe of a server with no session has them. A close of a connection that was up is a loss (lost).
		bool wanted = ReconnectWanted();
		bool lost = connected && wanted;
		transport.Close();
		connected = false;
		pingOutstanding = false;
		receiver.Reset();
		if constexpr (subscriptionCount > 0U) {
			if (connectionCleanSession && !wanted) {
				subscriptions.Clear();
			} else {
				subscriptions.ClearPending();
			}
		}

		if constexpr (SessionStoreType::keepsSession) {
			if (connectionCleanSession) {
				DropStoredSession();
			}
		} else {
			DropStoredSession();
		}

		if constexpr (reconnectBuilt) {
			if (lost) {
				reconnection.nextDelayMs = reconnectInitialDelayMs;
				ScheduleAttempt();
				NotifyConnection(ConnectionEvent::Lost, reason);
			}
		}

		return reason;
	}


	// Discards the session that the client holds: the subscriptions are cleared unless keepSubscriptions, and the store is dropped (DropStoredSession).
	// It is called by Connect with Clean Session 1, before CONNECT is sent (MQTT-3.1.2-6), and by Connect with Session Present 0 (MQTT 3.1.1 section
	// 3.2.2.2). An automatic attempt of the reconnect module passes keepSubscriptions: the store still goes, but the subscriptions are resubscribed
	// after the CONNACK rather than discarded. A store that does not keep the session is already empty while the client is disconnected, since every
	// close dropped it, so the store is not called for it: its calls stay those of a close.
	void DiscardSession(bool keepSubscriptions) {
		if constexpr (subscriptionCount > 0U) {
			if (!keepSubscriptions) {
				subscriptions.Clear();
			}
		}

		if constexpr (SessionStoreType::keepsSession) {
			DropStoredSession();
		}
	}


	// The identity key of a session: the 32-bit FNV-1a hash of the host, a zero byte, the port in two bytes, the Client Identifier, a zero byte,
	// and a marker byte with the User Name when one is given. The inputs are the caller's own settings, so the hash only has to tell them apart.
	static uint32 SessionKey(const char* host, uint16 port, std::string_view clientIdentifier, std::optional<std::string_view> userName) {
		uint32 hash = 2166136261U;
		auto feed = [&hash](uint8 byte) {
			hash ^= byte;
			hash *= 16777619U;
		};

		for (const char* character = host; *character != '\0'; character++) {
			feed(static_cast<uint8>(*character));
		}

		feed(0U);
		feed(static_cast<uint8>(port >> 8U));
		feed(static_cast<uint8>(port & 0xFFU));
		for (char character : clientIdentifier) {
			feed(static_cast<uint8>(character));
		}

		feed(0U);
		if (userName.has_value()) {
			feed(1U);
			for (char character : *userName) {
				feed(static_cast<uint8>(character));
			}
		}

		return hash;
	}


	// Reports and frees each outbound entry with noConnection, and clears the store, the inbound identifiers too. It is the end of the session.
	void DropStoredSession() {
		if constexpr (qualityOneBuilt) {
			ReportInFlight();
		}

		sessionStore.Clear();
	}


	// What Connect does with the session once the CONNACK is accepted (see Connect). With Clean Session 1 there is no session to resume. With
	// Clean Session 0 and Session Present 0 the held session is discarded. With Session Present 1 the kept entries are resent.
	ResultStatus ResumeSession(bool cleanSession, bool sessionPresent, bool automatic) {
		if (cleanSession) {
			return ResultStatus::ok;
		}

		if (!sessionPresent) {
			DiscardSession(automatic);
			return ResultStatus::ok;
		}

		return ResendSession();
	}


	// Resends the kept session after an accepted CONNACK with Session Present 1 (MQTT 3.1.1 sections 4.4 and 4.6). Each entry goes out in the order
	// it was first sent (MQTT-4.6.0-1): an entry that waits for its PUBACK or PUBREC is sent again as a PUBLISH, and an entry that waits for its
	// PUBCOMP as its PUBREL (MQTT-4.4.0-1). The store is not changed here, so the views of its entries stay valid. A write that fails closes the
	// connection and returns its error, and the store keeps its entries, since the session is kept. With the default store the store is empty
	// here, because the close before it cleared the store, so nothing is sent.
	ResultStatus ResendSession() {
		if constexpr (!qualityOneBuilt) {
			return ResultStatus::ok;
		}

		std::size_t count = sessionStore.GetOutboundCount();
		for (std::size_t index = 0U; index < count; index++) {
			OutboundEntry entry = sessionStore.GetOutbound(index);
			ResultStatus status = ResultStatus::ok;
			if (entry.state == OutboundState::AwaitingComplete) {
				status = SendPublishResponse(PacketType::PublishRelease, entry.packetIdentifier);
			} else {
				status = ResendPublish(entry);
			}

			if (status != ResultStatus::ok) {
				return status;
			}
		}

		return ResultStatus::ok;
	}


	// Sends one kept PUBLISH again, with DUP 1 (MQTT-3.3.1-1), its Packet Identifier, topic, payload, QoS and retain. The head is written as
	// PublishInFlight writes it, then the payload. A failed write closes the connection, and the store keeps the entry.
	ResultStatus ResendPublish(const OutboundEntry& entry) {
		if constexpr (version5) {
			return ResendPublishVersion5(entry);
		} else {
			PublishPacket packet;
			packet.topic = entry.topic;
			packet.payload = entry.payload;
			packet.quality = entry.quality;
			packet.retain = entry.retain;
			packet.duplicate = true;
			packet.packetIdentifier = entry.packetIdentifier;

			Writer writer{ std::span<uint8>(sendBuffer) };
			ResultStatus status = packet.EncodeHead(version, writer);
			if (status != ResultStatus::ok) {
				return CloseConnection(status);
			}

			status = Transmit(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
			if (status == ResultStatus::ok && !entry.payload.empty()) {
				status = Transmit(entry.payload);
			}

			if (status != ResultStatus::ok) {
				return CloseConnection(status);
			}

			return ResultStatus::ok;
		}
	}


	// The resend of MQTT 5.0: the PUBLISH with DUP set, whose head must fit the server's Maximum Packet Size with its payload (MQTT-3.2.2-15). The stored
	// form is the Property Length and the properties, then the payload (see PublishInFlightVersion5). The properties are read back from it, and the
	// packet is encoded from them, so the resend carries the same properties, byte for byte (MQTT-4.4.0-1). The views point into the store, which does not
	// change during the resend.
	ResultStatus ResendPublishVersion5(const OutboundEntry& entry) requires version5 {
		Reader reader{ entry.payload };
		Result<Version5::PropertyReader> stored = Version5::PropertyReader::Read(Version5::PacketBit(PacketType::Publish), reader);
		if (stored.IsErr()) {
			return CloseConnection(ResultStatus::invalidData);
		}

		Version5::PropertyReader readStored = stored.Value();
		Version5::PublishPacket packet;
		packet.topic = entry.topic;
		packet.payload = entry.payload.last(reader.GetRemaining());
		packet.quality = entry.quality;
		packet.retain = entry.retain;
		packet.duplicate = true;
		packet.packetIdentifier = entry.packetIdentifier;
		std::optional<uint8> indicator = readStored.FindByte(Version5::PropertyIdentifier::PayloadFormatIndicator);
		if (indicator.has_value()) {
			packet.payloadFormatIndicator = *indicator == 1U;
		}

		packet.messageExpiryInterval = readStored.FindFourByteInteger(Version5::PropertyIdentifier::MessageExpiryInterval);
		packet.responseTopic = readStored.FindUtf8String(Version5::PropertyIdentifier::ResponseTopic);
		packet.correlationData = readStored.FindBinaryData(Version5::PropertyIdentifier::CorrelationData);
		packet.contentType = readStored.FindUtf8String(Version5::PropertyIdentifier::ContentType);
		packet.userProperties = Version5::UserPropertyView(readStored.GetBlock());

		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.EncodeHead(writer);
		if (status == ResultStatus::ok) {
			status = CheckServerPacketSize(writer.GetSize() + packet.payload.size());
		}

		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		status = Transmit(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status == ResultStatus::ok && !packet.payload.empty()) {
			status = Transmit(packet.payload);
		}

		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		return ResultStatus::ok;
	}


	// The receive step that Poll and the waits of Subscribe and Unsubscribe share. It services the keep-alive at the current time. It reads
	// once, with the time left of the wait that began at since, cut short at the next keep-alive time, or 0 once timeoutMs has passed. A packet
	// that came is handled and released, and its status is returned. With no packet, expired is true when timeoutMs has passed, and the
	// status is ok. A close, by an error or by a message handler, shows in the status or in connected.
	ResultStatus ReceiveStep(uint32 since, uint32 timeoutMs, bool& expired) {
		uint32 now = Now();
		ResultStatus status = ServiceKeepAlive(now);
		if (status != ResultStatus::ok) {
			return status;
		}

		bool passed = Ticks::Elapsed(now, since, timeoutMs);
		uint32 waitMs = passed ? 0U : WaitTime(now, since, timeoutMs);
		Result<bool> received = receiver.Receive(transport, version, waitMs);
		if (received.IsErr()) {
			// A packet larger than the receive buffer is a Packet too large under MQTT 5.0 (section 3.1.2.11.4): the client sends 0x95 first.
			if constexpr (version5) {
				if (received.Error() == ResultStatus::outOfRange) {
					SendDisconnectPacket(Version5::ReasonCode::PacketTooLarge);
				}
			}

			return CloseConnection(received.Error());
		}

		expired = false;
		if (!received.Value()) {
			expired = passed;
			return ResultStatus::ok;
		}

		status = HandlePacket(receiver.GetPacket());
		receiver.Release();
		return status;
	}


	// Receives through ReceiveStep until the acknowledgement with type and identifier has arrived, or the wait has passed. The packets that
	// come meanwhile are handled as Poll does. It returns ok when the acknowledgement arrived (its return code is in the pending record),
	// noConnection when a message handler closed the connection, and otherwise the error that closed it. A wait that passes closes the
	// connection and returns timeout.
	ResultStatus WaitForAcknowledgement(PacketType type, uint16 identifier, uint32 timeoutMs) requires subscriptionsBuilt {
		subscriptions.pending = PendingAcknowledgement{};
		subscriptions.pending.waiting = true;
		subscriptions.pending.type = type;
		subscriptions.pending.packetIdentifier = identifier;

		uint32 since = Now();
		while (true) {
			bool expired = false;
			ResultStatus status = ReceiveStep(since, timeoutMs, expired);
			if (status != ResultStatus::ok) {
				subscriptions.pending.waiting = false;
				return status;
			}

			if (!connected) {
				subscriptions.pending.waiting = false;
				return ResultStatus::noConnection;
			}

			if (subscriptions.pending.arrived) {
				subscriptions.pending.waiting = false;
				return ResultStatus::ok;
			}

			if (expired) {
				subscriptions.pending.waiting = false;
				return CloseConnection(ResultStatus::timeout);
			}
		}
	}


	// The CONNACK wait of Connect. It reads with the time left, and it returns timeout (and closes) when timeoutMs has passed with no packet.
	ResultStatus WaitForConnectAcknowledge(bool cleanSession, uint32 timeoutMs, bool& sessionPresent) {
		uint32 since = Now();
		while (true) {
			uint32 now = Now();
			bool passed = Ticks::Elapsed(now, since, timeoutMs);
			uint32 waitMs = passed ? 0U : timeoutMs - (now - since);
			Result<bool> received = receiver.Receive(transport, version, waitMs);
			if (received.IsErr()) {
				return CloseConnection(received.Error());
			}

			if (received.Value()) {
				return ReadConnectAcknowledge(cleanSession, sessionPresent);
			}

			if (Ticks::Elapsed(Now(), since, timeoutMs)) {
				return CloseConnection(ResultStatus::timeout);
			}
		}
	}


	// The CONNACK wait of MQTT 5.0: the same wait, which reads the CONNACK with ReadConnectAcknowledgeVersion5 (it also reports an assigned Client Identifier).
	ResultStatus WaitForConnectAcknowledgeVersion5(bool cleanStart, uint32 timeoutMs, bool& sessionPresent, bool& assigned) requires version5 {
		uint32 since = Now();
		while (true) {
			uint32 now = Now();
			bool passed = Ticks::Elapsed(now, since, timeoutMs);
			uint32 waitMs = passed ? 0U : timeoutMs - (now - since);
			Result<bool> received = receiver.Receive(transport, version, waitMs);
			if (received.IsErr()) {
				return CloseConnection(received.Error());
			}

			if (received.Value()) {
				return ReadConnectAcknowledgeVersion5(cleanStart, sessionPresent, assigned);
			}

			if (Ticks::Elapsed(Now(), since, timeoutMs)) {
				return CloseConnection(ResultStatus::timeout);
			}
		}
	}


	// Checks the first packet, which must be a CONNACK (MQTT 3.2.0-1), and the code of it. It releases the packet.
	ResultStatus ReadConnectAcknowledge(bool cleanSession, bool& sessionPresent) {
		const Packet& packet = receiver.GetPacket();
		if (packet.header.type != PacketType::ConnectAcknowledge) {
			return CloseConnection(ResultStatus::protocolError);
		}

		Result<ConnectAcknowledgePacket> acknowledge = ConnectAcknowledgePacket::Decode(version, packet.header.flags, packet.body);
		receiver.Release();
		if (acknowledge.IsErr()) {
			return CloseConnection(acknowledge.Error());
		}

		// The server MUST send Session Present 0 when it accepts a connection with CleanSession 1 (MQTT-3.2.2-1). The breach is a
		// protocol violation (section 4.8).
		if (cleanSession && acknowledge.Value().sessionPresent) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (acknowledge.Value().code != 0U) {
			return CloseConnection(ConnectReturnStatus(acknowledge.Value().code));
		}

		sessionPresent = acknowledge.Value().sessionPresent;
		connected = true;
		return ResultStatus::ok;
	}


	// The status of a refused CONNACK, by its return code (MQTT 3.1.1 section 3.2.2.3, Table 3.1):
	//   1 unacceptable protocol level  -> notSupported
	//   2 identifier rejected          -> invalidParameter
	//   3 server unavailable           -> serviceUnavailable
	//   4 bad user name or password    -> authenticationFailed
	//   5 not authorized               -> authorizationFailed
	//   6 to 255, reserved             -> protocolError
	static ResultStatus ConnectReturnStatus(uint8 code) {
		if (code == static_cast<uint8>(ConnectReturnCode::UnacceptableProtocolVersion)) {
			return ResultStatus::notSupported;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::IdentifierRejected)) {
			return ResultStatus::invalidParameter;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::ServerUnavailable)) {
			return ResultStatus::serviceUnavailable;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::BadUserNameOrPassword)) {
			return ResultStatus::authenticationFailed;
		}

		if (code == static_cast<uint8>(ConnectReturnCode::NotAuthorized)) {
			return ResultStatus::authorizationFailed;
		}

		return ResultStatus::protocolError;
	}


	// The keep-alive of one pass of Poll: the PINGREQ, or the close when the PINGRESP is overdue. The keep-alive time is measured from the
	// last write, and from the PINGREQ while one is outstanding (MQTT 3.1.2.10).
	ResultStatus ServiceKeepAlive(uint32 now) {
		uint32 keepAliveMs = GetKeepAliveMs();
		if (keepAliveMs == 0U) {
			return ResultStatus::ok;
		}

		if (pingOutstanding) {
			if (Ticks::Elapsed(now, pingSentMs, keepAliveMs)) {
				return CloseConnection(ResultStatus::timeout);
			}

			return ResultStatus::ok;
		}

		if (!Ticks::Elapsed(now, lastSendMs, keepAliveMs)) {
			return ResultStatus::ok;
		}

		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = ResultStatus::ok;
		if constexpr (version5) {
			Version5::PingRequestPacket packet5;
			status = packet5.Encode(writer);
		} else {
			PingRequestPacket packet;
			status = packet.Encode(version, writer);
		}
		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		status = Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status != ResultStatus::ok) {
			return status;
		}

		pingOutstanding = true;
		pingSentMs = lastSendMs;
		return ResultStatus::ok;
	}


	// The wait of one Receive in Poll: the time left of the poll, cut short at the next keep-alive time. ServiceKeepAlive ran at now, so
	// the keep-alive time is still ahead and the time left is at least 1.
	uint32 WaitTime(uint32 now, uint32 since, uint32 timeoutMs) const {
		uint32 pollLeftMs = timeoutMs - (now - since);
		uint32 keepAliveMs = GetKeepAliveMs();
		if (keepAliveMs == 0U) {
			return pollLeftMs;
		}

		uint32 measuredFrom = pingOutstanding ? pingSentMs : lastSendMs;
		uint32 keepAliveLeftMs = keepAliveMs - (now - measuredFrom);
		return std::min(pollLeftMs, keepAliveLeftMs);
	}


	// Handles one complete packet. A packet that this core does not expect closes the connection. A PUBLISH goes to HandlePublish. A PINGRESP
	// clears the outstanding PINGREQ. A SUBACK or an UNSUBACK is taken by the wait that awaits it (HandleAcknowledgement); with no
	// subscription table, or with nothing awaited, it is a protocol error (MQTT 3.1.1 section 4.8). A PUBACK is taken by
	// HandlePublishAcknowledge when the QoS 1 module is built, and it is a protocol error otherwise. The PUBREC, PUBREL and PUBCOMP packets of the
	// QoS 2 module are taken by their handlers when that module is built, and they are protocol errors otherwise.
	ResultStatus HandlePacket(const Packet& packet) {
		if constexpr (version5) {
			if (packet.header.type == PacketType::Disconnect) {
				return HandlePeerDisconnect(packet);
			}

			if (packet.header.type == PacketType::PingResponse) {
				Result<Version5::PingResponsePacket> response5 = Version5::PingResponsePacket::Decode(packet.header.flags, packet.body);
				if (response5.IsErr()) {
					return CloseConnection(response5.Error());
				}

				pingOutstanding = false;
				return ResultStatus::ok;
			}
		}

		if (packet.header.type == PacketType::Publish) {
			return HandlePublish(packet);
		}

		if (packet.header.type == PacketType::PingResponse) {
			Result<PingResponsePacket> response = PingResponsePacket::Decode(version, packet.header.flags, packet.body);
			if (response.IsErr()) {
				return CloseConnection(response.Error());
			}

			pingOutstanding = false;
			return ResultStatus::ok;
		}

		if constexpr (subscriptionCount > 0U) {
			if (packet.header.type == PacketType::SubscribeAcknowledge || packet.header.type == PacketType::UnsubscribeAcknowledge) {
				return HandleAcknowledgement(packet);
			}
		}

		if constexpr (qualityOneBuilt) {
			if (packet.header.type == PacketType::PublishAcknowledge) {
				return HandlePublishAcknowledge(packet);
			}
		}

		if constexpr (qualityTwoBuilt) {
			if (packet.header.type == PacketType::PublishReceived) {
				return HandlePublishReceived(packet);
			}

			if (packet.header.type == PacketType::PublishRelease) {
				return HandlePublishRelease(packet);
			}

			if (packet.header.type == PacketType::PublishComplete) {
				return HandlePublishComplete(packet);
			}
		}

		return CloseConnection(ResultStatus::protocolError);
	}


	// The SUBACK or UNSUBACK that a wait awaits. It must be the awaited type with the Packet Identifier of the request (MQTT 3.1.1 section
	// 3.8.4, MQTT-3.8.4-2, and section 3.11), and a SUBACK must carry one return code for the one filter sent (MQTT-3.8.4-5). Any other
	// acknowledgement is a protocol error, because nothing awaits it. The return code is kept in the pending record for Subscribe.
	ResultStatus HandleAcknowledgement(const Packet& packet) requires subscriptionsBuilt {
		if constexpr (version5) {
			return HandleAcknowledgementVersion5(packet);
		}

		if (!subscriptions.pending.waiting || packet.header.type != subscriptions.pending.type) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (packet.header.type == PacketType::SubscribeAcknowledge) {
			Result<SubscribeAcknowledgePacket> acknowledge = SubscribeAcknowledgePacket::Decode(version, packet.header.flags, packet.body);
			if (acknowledge.IsErr()) {
				return CloseConnection(acknowledge.Error());
			}

			if (acknowledge.Value().packetIdentifier != subscriptions.pending.packetIdentifier) {
				return CloseConnection(ResultStatus::protocolError);
			}

			if (acknowledge.Value().returnCodes.size() != 1U) {
				return CloseConnection(ResultStatus::protocolError);
			}

			subscriptions.pending.returnCode = acknowledge.Value().returnCodes[0];
		} else {
			Result<UnsubscribeAcknowledgePacket> acknowledge = UnsubscribeAcknowledgePacket::Decode(version, packet.header.flags, packet.body);
			if (acknowledge.IsErr()) {
				return CloseConnection(acknowledge.Error());
			}

			if (acknowledge.Value().packetIdentifier != subscriptions.pending.packetIdentifier) {
				return CloseConnection(ResultStatus::protocolError);
			}
		}

		subscriptions.pending.arrived = true;
		return ResultStatus::ok;
	}


	// A PUBLISH from the server, at QoS 0, or at QoS 1 when the QoS 1 module is built. The message goes to each active subscription whose filter
	// matches its topic, once per subscription, and when none matches it goes to the catch-all (MQTT 3.1.1 section 3.3.5: where filters overlap,
	// the server may send one copy per matching subscription, and each one is dispatched). The views of the message are valid during the call
	// only: they point into the receive buffer, which the loop releases after this returns.
	//
	// A QoS 2 PUBLISH is handled by HandleExactlyOncePublish with the QoS 2 module built. Without it, a QoS 2 PUBLISH is refused, because the client
	// never asks for QoS 2 then, and the server must not send above the granted QoS (MQTT-3.3.5-1). A QoS 1 PUBLISH with the module off is refused
	// the same way, as it was before the module. A QoS 1 PUBLISH with the module built is
	// dispatched even when its DUP flag is set: after the PUBACK, a PUBLISH with the same identifier is a new publication whatever its DUP flag
	// (MQTT 3.1.1 section 4.3.2, MQTT-4.3.2-2), so the duplicate of an at-least-once message is delivered again. The PUBACK follows the dispatch
	// (MQTT-4.3.2-2), and it is not sent when a message handler closed the connection.
	//
	// While the handlers run, dispatching is set, so Subscribe, Unsubscribe, Poll and Connect return busy. Publish is safe: it writes the
	// send buffer, which this path does not use until the PUBACK. Disconnect is safe: it resets the receiver, and the loop reads the closed state
	// and returns before it reads again, and the walk over the subscriptions stops at once, since the close drops them. A close also skips the
	// catch-all.
	ResultStatus HandlePublish(const Packet& packet) {
		if constexpr (version5) {
			return HandlePublishVersion5(packet);
		} else {
			Result<PublishPacket> publish = PublishPacket::Decode(version, packet.header.flags, packet.body);
			if (publish.IsErr()) {
				return CloseConnection(publish.Error());
			}

			const PublishPacket& received = publish.Value();
			if constexpr (!qualityTwoBuilt) {
				if (received.quality == QualityOfService::ExactlyOnce) {
					return CloseConnection(ResultStatus::protocolError);
				}
			}

			if constexpr (!qualityOneBuilt) {
				if (received.quality != QualityOfService::AtMostOnce) {
					return CloseConnection(ResultStatus::protocolError);
				}
			}

			if constexpr (qualityTwoBuilt) {
				if (received.quality == QualityOfService::ExactlyOnce) {
					return HandleExactlyOncePublish(received);
				}
			}

			Message message{ received.topic, received.payload, received.quality, received.retain, received.duplicate };
			DispatchMessage(message);
			if constexpr (qualityOneBuilt) {
				if (received.quality == QualityOfService::AtLeastOnce && connected) {
					return SendPublishResponse(PacketType::PublishAcknowledge, received.packetIdentifier);
				}
			}

			return ResultStatus::ok;
		}
	}


	// The PUBLISH of MQTT 5.0 from the server: the same checks, dispatch and PUBACK as HandlePublish of 3.1.1, on the 5.0 packet. Without the inbound
	// table this client sends Topic Alias Maximum 0, so any Topic Alias from the server is a Protocol Error: DISCONNECT 0x94 (MQTT 5.0 section 3.3.4).
	ResultStatus HandlePublishVersion5(const Packet& packet) requires version5 {
		if constexpr (inboundAliasesBuilt) {
			ResultStatus aliasStatus = CheckInboundAliasRange(packet);
			if (aliasStatus != ResultStatus::ok) {
				return aliasStatus;
			}
		} else {
			if (Version5::PublishPacket::ReadTopicAlias(packet.header.flags, packet.body).has_value()) {
				SendDisconnectPacket(Version5::ReasonCode::TopicAliasInvalid);
				return CloseConnection(ReasonStatus(static_cast<uint8>(Version5::ReasonCode::TopicAliasInvalid)));
			}
		}

		Result<Version5::PublishPacket> publish5 = Version5::PublishPacket::Decode(packet.header.flags, packet.body);
		if (publish5.IsErr()) {
			return CloseConnection(publish5.Error());
		}

		if constexpr (inboundAliasesBuilt) {
			ResultStatus resolved = ResolveInboundAlias(publish5.Value());
			if (resolved != ResultStatus::ok) {
				return resolved;
			}
		}

		const Version5::PublishPacket& received = publish5.Value();
		if constexpr (!qualityTwoBuilt) {
			if (received.quality == QualityOfService::ExactlyOnce) {
				return CloseConnection(ResultStatus::protocolError);
			}
		}

		if constexpr (!qualityOneBuilt) {
			if (received.quality != QualityOfService::AtMostOnce) {
				return CloseConnection(ResultStatus::protocolError);
			}
		}

		if constexpr (qualityTwoBuilt) {
			if (received.quality == QualityOfService::ExactlyOnce) {
				return HandleExactlyOncePublishVersion5(received);
			}
		}

		Message message = MakeMessageVersion5(received);
		DispatchMessage(message);
		if constexpr (qualityOneBuilt) {
			if (received.quality == QualityOfService::AtLeastOnce && connected) {
				return SendPublishResponse(PacketType::PublishAcknowledge, received.packetIdentifier);
			}
		}

		return ResultStatus::ok;
	}


	// The Topic Alias range of an inbound PUBLISH (MQTT 5.0 section 3.3.4): an alias of 0, or above the Topic Alias Maximum that this client sent in
	// CONNECT, is a Protocol Error that the receiver answers with DISCONNECT 0x94 (Topic Alias invalid), and the connection closes (MQTT-3.3.2-10, and
	// section 4.13). It is checked before Decode, which refuses a zero alias with protocolError: the 0x94 is the code for both. Without TopicAliases() the
	// alias is not checked here, and an alias from the server is not refused (see the wiki).
	ResultStatus CheckInboundAliasRange(const Packet& packet) requires inboundAliasesBuilt {
		std::optional<uint16> alias = Version5::PublishPacket::ReadTopicAlias(packet.header.flags, packet.body);
		if (!alias.has_value()) {
			return ResultStatus::ok;
		}

		std::size_t value = static_cast<std::size_t>(*alias);
		if (value == 0U || value > topicAliasInboundCount) {
			SendDisconnectPacket(Version5::ReasonCode::TopicAliasInvalid);
			return CloseConnection(ReasonStatus(static_cast<uint8>(Version5::ReasonCode::TopicAliasInvalid)));
		}

		return ResultStatus::ok;
	}


	// The Topic of an inbound PUBLISH with a Topic Alias, once its range is checked (MQTT 5.0 section 3.3.2.3.4 and the rules of section 3.3.4). A PUBLISH
	// with a topic sets the alias to that topic, and a later one with the alias redefines it (MQTT-3.3.2-10). A PUBLISH with an empty topic takes the topic
	// of its alias, and an alias that has none yet is a Protocol Error (0x82, sent by CloseConnection). A topic longer than the table entry cannot be
	// kept, so the client refuses the PUBLISH with DISCONNECT 0x97 (Quota exceeded), which is an implementation limit (section 2.4), and delivers nothing.
	ResultStatus ResolveInboundAlias(Version5::PublishPacket& received) requires inboundAliasesBuilt {
		if (!received.topicAlias.has_value()) {
			return ResultStatus::ok;
		}

		TopicAliasEntry& entry = inboundAliases.value.entries[static_cast<std::size_t>(*received.topicAlias) - 1U];
		if (!received.topic.empty()) {
			if (received.topic.size() > topicAliasMaxLength) {
				SendDisconnectPacket(Version5::ReasonCode::QuotaExceeded);
				return CloseConnection(ResultStatus::outOfRange);
			}

			std::copy(received.topic.begin(), received.topic.end(), entry.bytes.begin());
			entry.size = received.topic.size();
			return ResultStatus::ok;
		}

		if (entry.size == 0U) {
			return CloseConnection(ResultStatus::protocolError);
		}

		received.topic = std::string_view(entry.bytes.data(), entry.size);
		return ResultStatus::ok;
	}


	// The message of a received PUBLISH of MQTT 5.0: its views, and its properties (MessageProperties) with each Subscription Identifier it carries. The
	// views point into the receive buffer, as they do for a 3.1.1 message.
	static Message MakeMessageVersion5(const Version5::PublishPacket& received) requires version5 {
		Message message{ received.topic, received.payload, received.quality, received.retain, received.duplicate };
		if (received.payloadFormatIndicator.has_value()) {
			message.properties.payloadFormatIndicator = static_cast<uint8>(*received.payloadFormatIndicator ? 1U : 0U);
		}

		message.properties.messageExpiryIntervalSeconds = received.messageExpiryInterval;
		message.properties.contentType = received.contentType;
		message.properties.responseTopic = received.responseTopic;
		message.properties.correlationData = received.correlationData;
		message.properties.userProperties = received.userProperties;
		message.properties.subscriptionIdentifiers = received.subscriptionIdentifiers;
		return message;
	}


	// Calls the message handlers for one message: each active subscription whose filter matches its topic, and the catch-all when none does. A
	// close from a handler stops the walk, since the close drops the subscriptions and the catch-all is skipped. While the handlers run, dispatching
	// is set (see HandlePublish).
	void DispatchMessage(const Message& message) {
		bool matched = false;
		dispatching = true;
		if constexpr (subscriptionCount > 0U) {
			for (SlotType& slot : subscriptions.slots) {
				if (!connected) {
					break;
				}

				if (slot.active && Topic::Matches(slot.Filter(), message.topic)) {
					matched = true;
					HandlerType handler = slot.handler;
					handler(message);
				}
			}
		}

		if (connected && !matched && messageHandler) {
			HandlerType handler = messageHandler;
			handler(message);
		}

		dispatching = false;
	}


	// The QoS 2 PUBLISH of the server, for a client built with QoS 2 (MQTT 3.1.1 section 4.3.3, the receiver's steps, MQTT-4.3.3-2). A Packet
	// Identifier that the inbound table does not hold is a new message: it is stored, then dispatched, then answered with PUBREC. If the table is
	// full, the connection closes with filled before anything is dispatched. 3.1.1 has no receive maximum, so inFlight is the bound: it is the
	// number of the server's QoS 2 messages that may wait for their PUBREL. A Packet Identifier that the table holds is a resend: the message is
	// not dispatched again, and PUBREC is sent again, as section 4.3.3 requires. The DUP flag does not decide this; the identifier does.
	//
	// A close from a handler sends no PUBREC. The stored identifier outlives the close only with a store that keeps the session and Clean Session 0
	// (CloseConnection), and then a resent PUBLISH with it is not dispatched again (MQTT 3.1.1 section 4.3.3).
	ResultStatus HandleExactlyOncePublish(const PublishPacket& received) {
		uint16 identifier = received.packetIdentifier;
		if (!sessionStore.HasInbound(identifier)) {
			ResultStatus added = sessionStore.AddInbound(identifier);
			if (added != ResultStatus::ok) {
				return CloseConnection(added);
			}

			Message message{ received.topic, received.payload, received.quality, received.retain, received.duplicate };
			DispatchMessage(message);
		}

		if (!connected) {
			return ResultStatus::ok;
		}

		return SendPublishResponse(PacketType::PublishReceived, identifier);
	}


	// The QoS 2 PUBLISH of MQTT 5.0 (see HandleExactlyOncePublish). Under 5.0 the inbound table is the Receive Maximum that the client sent: more QoS 2
	// PUBLISH packets than that are a DISCONNECT with 0x93 (MQTT 5.0 section 3.3.4, MQTT-3.3.4-8 and MQTT-3.3.4-9).
	ResultStatus HandleExactlyOncePublishVersion5(const Version5::PublishPacket& received) requires version5 {
		uint16 identifier = received.packetIdentifier;
		if (!sessionStore.HasInbound(identifier)) {
			ResultStatus added = sessionStore.AddInbound(identifier);
			if (added != ResultStatus::ok) {
				SendDisconnectPacket(Version5::ReasonCode::ReceiveMaximumExceeded);
				return CloseConnection(added);
			}

			Message message = MakeMessageVersion5(received);
			DispatchMessage(message);
		}

		if (!connected) {
			return ResultStatus::ok;
		}

		return SendPublishResponse(PacketType::PublishReceived, identifier);
	}


	// The PUBREL of the server (MQTT 3.1.1 section 3.6, and section 4.3.3). The identifier leaves the inbound table when the table holds it. The
	// PUBCOMP with the same identifier is sent in either case: a PUBREL for an identifier that is not held still gets its PUBCOMP (MQTT-4.3.3-2).
	// After the PUBCOMP the identifier is a new message if the server sends it again.
	ResultStatus HandlePublishRelease(const Packet& packet) {
		if constexpr (version5) {
			Result<Version5::PublishResponsePacket> release5 = Version5::PublishResponsePacket::Decode(packet.header.type, packet.header.flags, packet.body);
			if (release5.IsErr()) {
				return CloseConnection(release5.Error());
			}

			uint16 releasedIdentifier = release5.Value().packetIdentifier;
			sessionStore.RemoveInbound(releasedIdentifier);
			return SendPublishResponse(PacketType::PublishComplete, releasedIdentifier);
		}

		Result<PublishResponsePacket> release = PublishResponsePacket::Decode(version, packet.header.type, packet.header.flags, packet.body);
		if (release.IsErr()) {
			return CloseConnection(release.Error());
		}

		uint16 identifier = release.Value().packetIdentifier;
		sessionStore.RemoveInbound(identifier);
		return SendPublishResponse(PacketType::PublishComplete, identifier);
	}


	// Sends one of the four acknowledgements of a PUBLISH (PUBACK, PUBREC, PUBREL or PUBCOMP) with its Packet Identifier (MQTT 3.1.1 sections 3.4 to
	// 3.7). The PUBACK of an incoming QoS 1 PUBLISH is sent after the dispatch, once the message handlers have accepted the message (MQTT-4.3.2-2). A
	// packet that does not encode is a fault of the client, and it closes the connection. A write that fails closes it in Send.
	ResultStatus SendPublishResponse(PacketType type, uint16 identifier) {
		if constexpr (version5) {
			return SendPublishResponseVersion5(type, identifier);
		} else {
			PublishResponsePacket acknowledgement{ type, identifier };
			Writer writer{ std::span<uint8>(sendBuffer) };
			ResultStatus status = acknowledgement.Encode(version, writer);
			if (status != ResultStatus::ok) {
				return CloseConnection(status);
			}

			return Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		}
	}


	// The PUBACK, PUBREC, PUBREL or PUBCOMP of MQTT 5.0, which is sent with the Reason Code Success and no properties in its short form (MQTT 5.0
	// section 3.4.2.1). The packet must fit the server's Maximum Packet Size (MQTT-3.2.2-15).
	ResultStatus SendPublishResponseVersion5(PacketType type, uint16 identifier) requires version5 {
		Version5::PublishResponsePacket acknowledgement5;
		acknowledgement5.type = type;
		acknowledgement5.packetIdentifier = identifier;
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = acknowledgement5.Encode(writer);
		if (status == ResultStatus::ok) {
			status = CheckServerPacketSize(writer.GetSize());
		}

		if (status != ResultStatus::ok) {
			return CloseConnection(status);
		}

		return Send(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
	}


	// The PUBACK of a QoS 1 PUBLISH that this client sent (MQTT 3.1.1 sections 3.4 and 4.3.2). Its identifier must be one that is in flight, and
	// the entry must be a QoS 1 entry: the entry is freed, and the delivery handler is called with ok. A PUBACK for an identifier that is not in
	// flight closes the connection with protocolError. A PUBACK for an entry of QoS 2 closes it the same way: section 3.4 says a PUBACK answers a
	// PUBLISH at QoS 1, so the answer of a QoS 2 entry is the PUBREC and the PUBCOMP (section 4.3.3). The spec states no rule for either case. The
	// close is the core's rule for an acknowledgement that nothing awaits (MQTT 3.1.1 section 4.8, MQTT-4.8.0-1), the same rule that a SUBACK with
	// no SUBSCRIBE waiting follows.
	ResultStatus HandlePublishAcknowledge(const Packet& packet) {
		if constexpr (version5) {
			return HandlePublishAcknowledgeVersion5(packet);
		}

		Result<PublishResponsePacket> acknowledge = PublishResponsePacket::Decode(version, packet.header.type, packet.header.flags, packet.body);
		if (acknowledge.IsErr()) {
			return CloseConnection(acknowledge.Error());
		}

		uint16 identifier = acknowledge.Value().packetIdentifier;
		std::optional<OutboundState> state = sessionStore.GetOutboundState(identifier);
		if (!state.has_value()) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if constexpr (qualityTwoBuilt) {
			if (state.value() != OutboundState::AwaitingAcknowledge) {
				return CloseConnection(ResultStatus::protocolError);
			}
		}

		sessionStore.RemoveOutbound(identifier);
		NotifyDelivery(identifier, ResultStatus::ok);
		return ResultStatus::ok;
	}


	// The PUBREC of a QoS 2 PUBLISH that this client sent (MQTT 3.1.1 sections 3.5 and 4.3.3). The entry that waits for it gets a PUBREL with the
	// same Packet Identifier, and then waits for the PUBCOMP (MQTT-4.3.3-1: the PUBREL carries the identifier of the PUBLISH, and the PUBLISH is not
	// sent again after it). If the PUBREL cannot be written, the connection closes, as any failed write does. A PUBREC closes the connection with
	// protocolError in three cases, and the spec states no rule for them: its identifier is not in flight; its entry is a QoS 1 entry, which waits
	// for a PUBACK; or its entry already waits for the PUBCOMP, which is a second PUBREC. The close is the same rule as for a PUBACK that nothing
	// awaits (MQTT-4.8.0-1).
	ResultStatus HandlePublishReceived(const Packet& packet) {
		if constexpr (version5) {
			return HandlePublishReceivedVersion5(packet);
		}

		Result<PublishResponsePacket> received = PublishResponsePacket::Decode(version, packet.header.type, packet.header.flags, packet.body);
		if (received.IsErr()) {
			return CloseConnection(received.Error());
		}

		uint16 identifier = received.Value().packetIdentifier;
		std::optional<OutboundState> state = sessionStore.GetOutboundState(identifier);
		if (!state.has_value()) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (state.value() != OutboundState::AwaitingReceived) {
			return CloseConnection(ResultStatus::protocolError);
		}

		sessionStore.SetOutboundState(identifier, OutboundState::AwaitingComplete);
		return SendPublishResponse(PacketType::PublishRelease, identifier);
	}


	// The PUBCOMP of a QoS 2 PUBLISH that this client sent (MQTT 3.1.1 sections 3.7 and 4.3.3), the last packet of the exchange (MQTT-4.3.3-1). The
	// entry must wait for it: it is freed, and the delivery handler is called with ok. A PUBCOMP for an identifier that is not in flight, or for an
	// entry that does not wait for it (one that has no PUBREL sent yet, or a QoS 1 entry), closes the connection with protocolError, as a PUBREC
	// does (the core's rule for an unexpected acknowledgement, MQTT-4.8.0-1; the spec states no rule for these cases).
	ResultStatus HandlePublishComplete(const Packet& packet) {
		if constexpr (version5) {
			return HandlePublishCompleteVersion5(packet);
		}

		Result<PublishResponsePacket> complete = PublishResponsePacket::Decode(version, packet.header.type, packet.header.flags, packet.body);
		if (complete.IsErr()) {
			return CloseConnection(complete.Error());
		}

		uint16 identifier = complete.Value().packetIdentifier;
		std::optional<OutboundState> state = sessionStore.GetOutboundState(identifier);
		if (!state.has_value()) {
			return CloseConnection(ResultStatus::protocolError);
		}

		if (state.value() != OutboundState::AwaitingComplete) {
			return CloseConnection(ResultStatus::protocolError);
		}

		sessionStore.RemoveOutbound(identifier);
		NotifyDelivery(identifier, ResultStatus::ok);
		return ResultStatus::ok;
	}


	// Sends one PUBLISH at QoS 1 or QoS 2 and takes an outbound entry for it (MQTT 3.1.1 sections 4.3.2 and 4.3.3). The entry's state is
	// AwaitingAcknowledge for QoS 1, and AwaitingReceived for QoS 2 (OutboundState). The entry is added to the session store before anything is
	// written, so a full store returns filled, or the store's outOfRange, with nothing sent. The identifier is taken back then, as nothing used it.
	// The head is written as Publish writes it, then the payload. A write that fails takes the entry out of the store before the connection
	// closes, so no delivery report follows that error, as the caller has the error. The identifier is chosen by TakePacketIdentifier, so it is
	// not one that is in flight (MQTT 3.1.1 section 2.3.1).
	Result<uint16> PublishInFlight(std::string_view topic, std::span<const uint8> payload, bool retain, QualityOfService quality) {
		uint16 previousIdentifier = nextPacketIdentifier;
		uint16 identifier = TakePacketIdentifier();
		OutboundEntry entry;
		entry.packetIdentifier = identifier;
		entry.quality = quality;
		entry.state = quality == QualityOfService::ExactlyOnce ? OutboundState::AwaitingReceived : OutboundState::AwaitingAcknowledge;
		entry.retain = retain;
		entry.topic = topic;
		entry.payload = payload;
		ResultStatus status = sessionStore.AddOutbound(entry);
		if (status != ResultStatus::ok) {
			nextPacketIdentifier = previousIdentifier;
			return status;
		}

		PublishPacket packet;
		packet.topic = topic;
		packet.payload = payload;
		packet.quality = quality;
		packet.retain = retain;
		packet.packetIdentifier = identifier;

		Writer writer{ std::span<uint8>(sendBuffer) };
		status = packet.EncodeHead(version, writer);
		if (status != ResultStatus::ok) {
			sessionStore.RemoveOutbound(identifier);
			return status;
		}

		status = Transmit(std::span<const uint8>(sendBuffer.data(), writer.GetSize()));
		if (status == ResultStatus::ok && !payload.empty()) {
			status = Transmit(payload);
		}

		if (status != ResultStatus::ok) {
			sessionStore.RemoveOutbound(identifier);
			return CloseConnection(status);
		}

		return identifier;
	}


	// The QoS 1 or QoS 2 PUBLISH of MQTT 5.0 (see PublishInFlight). The in-flight window is checked first (CheckInFlightWindow). The whole packet is built
	// in the send buffer, so it must fit MaxPacketSize and the server's Maximum Packet Size (MQTT-3.2.2-15), and a refused packet is not stored. The store
	// keeps the entry's payload as one run of bytes: the Property Length and the properties, then the payload (the stored form, see ResendPublishVersion5).
	// That run is the tail of the packet in the send buffer, so the store copies it from there. Nothing is written to the transport before AddOutbound.
	Result<uint16> PublishInFlightVersion5(std::string_view topic, std::span<const uint8> payload, bool retain, QualityOfService quality,
		const PublishProperties& properties) requires version5 {
		if constexpr (outboundAliasesBuilt) {
			return PublishInFlightWithAliasesVersion5(topic, payload, retain, quality, properties);
		}

		ResultStatus windowStatus = CheckInFlightWindow();
		if (windowStatus != ResultStatus::ok) {
			return windowStatus;
		}

		uint16 previousIdentifier = nextPacketIdentifier;
		uint16 identifier = TakePacketIdentifier();
		Version5::PublishPacket packet = MakeVersion5Publish(topic, payload, retain, quality, identifier, properties);
		Writer writer{ std::span<uint8>(sendBuffer) };
		ResultStatus status = packet.EncodeHead(writer);
		if (status != ResultStatus::ok) {
			nextPacketIdentifier = previousIdentifier;
			return status;
		}

		// The head (the fixed header, the topic, the identifier and the property block) is in sendBuffer, and the payload is sent after it, as the
		// MQTT 3.1.1 PUBLISH is (PublishInFlight). So only the head must fit MaxPacketSize; the whole packet must fit the server's Maximum Packet Size.
		const std::size_t headSize = writer.GetSize();
		status = CheckServerPacketSize(headSize + payload.size());
		if (status != ResultStatus::ok) {
			nextPacketIdentifier = previousIdentifier;
			return status;
		}

		OutboundEntry entry;
		entry.packetIdentifier = identifier;
		entry.quality = quality;
		entry.state = quality == QualityOfService::ExactlyOnce ? OutboundState::AwaitingReceived : OutboundState::AwaitingAcknowledge;
		entry.retain = retain;
		entry.topic = topic;
		entry.payload = payload;
		const std::span<const uint8> propertyBlock(sendBuffer.data() + headSize - packet.GetPropertyBlockSize(), packet.GetPropertyBlockSize());
		status = sessionStore.AddOutboundWithProperties(entry, propertyBlock);
		if (status != ResultStatus::ok) {
			nextPacketIdentifier = previousIdentifier;
			return status;
		}

		status = Transmit(std::span<const uint8>(sendBuffer.data(), headSize));
		if (status == ResultStatus::ok && !payload.empty()) {
			status = Transmit(payload);
		}

		if (status != ResultStatus::ok) {
			sessionStore.RemoveOutbound(identifier);
			return CloseConnection(status);
		}

		return identifier;
	}


	// The automatic policy of the outbound Topic Aliases (MQTT 5.0 section 3.3.2.3.4), for one PUBLISH and the table as it stands. The server takes the
	// first min(the outbound count, its Topic Alias Maximum) aliases (MQTT-3.3.2-9), and no alias when that is 0. A topic in the table is sent as its
	// alias with an empty topic. Otherwise a free alias takes the topic, and when none is free the least recently used one is redefined with it, which
	// section 3.3.2.3.4 allows. A topic longer than the entries, and an empty topic, carry no alias. Nothing is changed here: CommitOutboundAlias records
	// the choice once the PUBLISH fits the buffer and the server's maximum.
	OutboundAliasChoice ChooseOutboundAlias(std::string_view topic) const requires outboundAliasesBuilt {
		OutboundAliasChoice choice;
		if (topic.empty() || topic.size() > topicAliasMaxLength) {
			return choice;
		}

		std::size_t usable = std::min(topicAliasOutboundCount, static_cast<std::size_t>(serverLimits.value.topicAliasMaximum));
		if (usable == 0U) {
			return choice;
		}

		const std::array<TopicAliasEntry, topicAliasOutboundCount>& entries = outboundAliases.value.entries;
		for (std::size_t index = 0U; index < usable; index++) {
			if (std::string_view(entries[index].bytes.data(), entries[index].size) == topic) {
				choice.alias = static_cast<uint16>(index + 1U);
				choice.sendTopic = false;
				choice.index = index;
				return choice;
			}
		}

		for (std::size_t index = 0U; index < usable; index++) {
			if (entries[index].size == 0U) {
				choice.alias = static_cast<uint16>(index + 1U);
				choice.index = index;
				return choice;
			}
		}

		// The table is full, so the entry whose last use is the oldest is redefined. The age is the wrap-safe difference of the stamps.
		std::size_t oldest = 0U;
		uint32 oldestAge = 0U;
		for (std::size_t index = 0U; index < usable; index++) {
			uint32 age = outboundAliases.value.useStamp - entries[index].lastUse;
			if (age > oldestAge) {
				oldestAge = age;
				oldest = index;
			}
		}

		choice.alias = static_cast<uint16>(oldest + 1U);
		choice.index = oldest;
		return choice;
	}


	// Records the choice of ChooseOutboundAlias once its PUBLISH is going out: the entry takes the topic when the alias is new or redefined, and its last use
	// becomes the next stamp. A choice with no alias changes nothing.
	void CommitOutboundAlias(const OutboundAliasChoice& choice, std::string_view topic) requires outboundAliasesBuilt {
		if (choice.alias == 0U) {
			return;
		}

		outboundAliases.value.useStamp++;
		TopicAliasEntry& entry = outboundAliases.value.entries[choice.index];
		entry.lastUse = outboundAliases.value.useStamp;
		if (choice.sendTopic) {
			std::copy(topic.begin(), topic.end(), entry.bytes.begin());
			entry.size = topic.size();
		}
	}


	// The PUBLISH of MQTT 5.0 that a choice sends: the topic is empty when the alias is in use, and the Topic Alias property is the alias. The other fields
	// are those of MakeVersion5Publish.
	static Version5::PublishPacket MakeAliasedPublish(std::string_view topic, std::span<const uint8> payload, bool retain, QualityOfService quality,
		uint16 identifier, const PublishProperties& properties, const OutboundAliasChoice& choice) requires outboundAliasesBuilt {
		Version5::PublishPacket packet = MakeVersion5Publish(choice.sendTopic ? topic : std::string_view(), payload, retain, quality, identifier, properties);
		if (choice.alias != 0U) {
			packet.topicAlias = choice.alias;
		}

		return packet;
	}


	// The QoS 0 PUBLISH of MQTT 5.0 with the outbound aliases: the policy, then the steps of PublishVersion5. The alias is recorded only when the head fits the
	// send buffer and the whole packet fits the server's Maximum Packet Size (MQTT-3.2.2-15), so a refused PUBLISH records nothing.
	ResultStatus PublishVersion5WithAliases(std::string_view topic, std::span<const uint8> payload, bool retain, const PublishProperties& properties)
		requires outboundAliasesBuilt {
		ResultStatus status = CheckServerRetain(retain);
		if (status != ResultStatus::ok) {
			return status;
		}

		OutboundAliasChoice choice = ChooseOutboundAlias(topic);
		Version5::PublishPacket packet = MakeAliasedPublish(topic, payload, retain, QualityOfService::AtMostOnce, 0U, properties, choice);
		Writer writer{ std::span<uint8>(sendBuffer) };
		status = packet.EncodeHead(writer);
		if (status != ResultStatus::ok) {
			return status;
		}

		std::size_t headSize = writer.GetSize();
		status = CheckServerPacketSize(headSize + payload.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		CommitOutboundAlias(choice, topic);
		status = Send(std::span<const uint8>(sendBuffer.data(), headSize));
		if (status != ResultStatus::ok || payload.empty()) {
			return status;
		}

		return Send(payload);
	}


	// The QoS 1 or QoS 2 PUBLISH of MQTT 5.0 with the outbound aliases (see PublishInFlightVersion5, which it replaces under the aliases). The stored form is
	// the PUBLISH without its alias: an alias belongs to one connection, and a resend sends the full topic (ResendPublishVersion5). So the property block of
	// the PUBLISH without the alias goes into the store first, and then the PUBLISH with its alias is built and checked. It is sent only when it fits, and a
	// refused PUBLISH leaves no entry and takes no identifier.
	Result<uint16> PublishInFlightWithAliasesVersion5(std::string_view topic, std::span<const uint8> payload, bool retain, QualityOfService quality,
		const PublishProperties& properties) requires outboundAliasesBuilt {
		ResultStatus windowStatus = CheckInFlightWindow();
		if (windowStatus != ResultStatus::ok) {
			return windowStatus;
		}

		uint16 previousIdentifier = nextPacketIdentifier;
		uint16 identifier = TakePacketIdentifier();
		OutboundAliasChoice choice = ChooseOutboundAlias(topic);
		Version5::PublishPacket stored = MakeVersion5Publish(topic, payload, retain, quality, identifier, properties);
		Writer storedWriter{ std::span<uint8>(sendBuffer) };
		ResultStatus status = stored.EncodeHead(storedWriter);
		if (status != ResultStatus::ok) {
			nextPacketIdentifier = previousIdentifier;
			return status;
		}

		const std::size_t storedHeadSize = storedWriter.GetSize();
		const std::span<const uint8> propertyBlock(sendBuffer.data() + storedHeadSize - stored.GetPropertyBlockSize(), stored.GetPropertyBlockSize());
		OutboundEntry entry;
		entry.packetIdentifier = identifier;
		entry.quality = quality;
		entry.state = quality == QualityOfService::ExactlyOnce ? OutboundState::AwaitingReceived : OutboundState::AwaitingAcknowledge;
		entry.retain = retain;
		entry.topic = topic;
		entry.payload = payload;
		status = sessionStore.AddOutboundWithProperties(entry, propertyBlock);
		if (status != ResultStatus::ok) {
			nextPacketIdentifier = previousIdentifier;
			return status;
		}

		Version5::PublishPacket packet = MakeAliasedPublish(topic, payload, retain, quality, identifier, properties, choice);
		Writer writer{ std::span<uint8>(sendBuffer) };
		status = packet.EncodeHead(writer);
		std::size_t headSize = writer.GetSize();
		if (status == ResultStatus::ok) {
			status = CheckServerPacketSize(headSize + payload.size());
		}

		if (status != ResultStatus::ok) {
			sessionStore.RemoveOutbound(identifier);
			nextPacketIdentifier = previousIdentifier;
			return status;
		}

		CommitOutboundAlias(choice, topic);
		status = Transmit(std::span<const uint8>(sendBuffer.data(), headSize));
		if (status == ResultStatus::ok && !payload.empty()) {
			status = Transmit(payload);
		}

		if (status != ResultStatus::ok) {
			sessionStore.RemoveOutbound(identifier);
			return CloseConnection(status);
		}

		return identifier;
	}


	// The PUBLISH of MQTT 5.0 that the arguments give (section 3.3): the Topic Name, the payload, the flags, the Packet Identifier at QoS above 0, and the
	// properties that PublishProperties gives. The packet is checked by its Encode, so an invalid field is refused there.
	static Version5::PublishPacket MakeVersion5Publish(std::string_view topic, std::span<const uint8> payload, bool retain, QualityOfService quality,
		uint16 identifier, const PublishProperties& properties) requires version5 {
		Version5::PublishPacket packet;
		packet.topic = topic;
		packet.payload = payload;
		packet.retain = retain;
		packet.quality = quality;
		packet.packetIdentifier = identifier;
		if (properties.payloadFormatIndicator.has_value()) {
			packet.payloadFormatIndicator = *properties.payloadFormatIndicator == 1U;
		}

		packet.messageExpiryInterval = properties.messageExpiryIntervalSeconds;
		packet.contentType = properties.contentType;
		packet.responseTopic = properties.responseTopic;
		packet.correlationData = properties.correlationData;
		packet.userPropertyPairs = properties.userProperties;
		return packet;
	}


	// The refusals of the PUBLISH properties, before anything is sent (section 3.3.2.3). The Payload Format Indicator is 0 or 1, the Response Topic is a
	// Topic Name with no wildcard (MQTT-3.3.2-14), the Correlation Data and the strings fit their types, and each User Property is valid UTF-8.
	ResultStatus CheckPublishProperties(const PublishProperties& properties) requires version5 {
		if (properties.payloadFormatIndicator.has_value() && *properties.payloadFormatIndicator > 1U) {
			return ResultStatus::invalidParameter;
		}

		if (properties.responseTopic.has_value() && !Topic::IsValidName(*properties.responseTopic)) {
			return ResultStatus::invalidParameter;
		}

		if (properties.contentType.has_value() && !IsValidString(*properties.contentType)) {
			return ResultStatus::invalidParameter;
		}

		if (properties.correlationData.has_value() && properties.correlationData->size() > MaxStringBytes) {
			return ResultStatus::outOfRange;
		}

		if (!Version5::AreStringPairsValid(properties.userProperties)) {
			return ResultStatus::invalidParameter;
		}

		return ResultStatus::ok;
	}


	// Calls the delivery handler with an identifier and its status. It runs as a message handler does (see HandlePublish): dispatching is set for the
	// call, so Subscribe, Unsubscribe, Poll, Connect and Flush return busy, and Publish and Disconnect are allowed. The previous value is restored,
	// since a close can come from inside a message handler. The handler is copied first, so a SetDeliveryHandler inside it takes effect later.
	void NotifyDelivery(uint16 identifier, ResultStatus status) {
		// The callers are not all under a QoS 1 check, so the module's field is read only in its if constexpr branch.
		if constexpr (qualityOneBuilt) {
			if (!deliveryHandler.handler) {
				return;
			}

			bool previous = dispatching;
			dispatching = true;
			DeliveryHandlerType handler = deliveryHandler.handler;
			handler(identifier, status);
			dispatching = previous;
		}
	}


	// Frees every outbound entry that is still in flight, in either state, in the order the store keeps them, and reports each one with noConnection
	// (MQTT 3.1.1 sections 4.3.2 and 4.3.3). It is called by DropStoredSession, which CloseConnection and DiscardSession use after the connection
	// state is reset, so no PUBACK or PUBCOMP can arrive
	// for these entries and a Publish from the handler gets noConnection. Each entry is removed before its report.
	void ReportInFlight() {
		while (sessionStore.GetOutboundCount() > 0U) {
			uint16 identifier = sessionStore.GetOutbound(0U).packetIdentifier;
			sessionStore.RemoveOutbound(identifier);
			NotifyDelivery(identifier, ResultStatus::noConnection);
		}
	}


	// The next Packet Identifier, from 1 to 65535: 0 is not a Packet Identifier (MQTT 3.1.1 section 2.3.1). Each PUBLISH at QoS 1 or 2, SUBSCRIBE and
	// UNSUBSCRIBE takes one. An identifier that is in flight is skipped, because it is not reused while its exchange is open: a QoS 1 identifier is
	// free after its PUBACK, and a QoS 2 identifier after its PUBCOMP (MQTT 3.1.1 section 2.3.1, MQTT-2.3.1-2 and MQTT-2.3.1-3). Without the QoS 1
	// module nothing is in flight, so none is skipped. The inbound identifiers of QoS 2 are not skipped: they are the server's numbers, and the
	// server assigns its own with the same rule (MQTT-2.3.1-4).
	uint16 TakePacketIdentifier() {
		while (true) {
			uint16 identifier = nextPacketIdentifier;
			nextPacketIdentifier = identifier == 0xFFFFU ? static_cast<uint16>(1U) : static_cast<uint16>(identifier + 1U);
			if constexpr (qualityOneBuilt) {
				if (sessionStore.GetOutboundState(identifier).has_value()) {
					continue;
				}
			}

			return identifier;
		}
	}
};


}
