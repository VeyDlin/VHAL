#pragma once
// The session store of the MQTT broker (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.1, 4.3.3, 4.4 and 4.6). It keeps the state of the Clean Session 0 clients
// between their connections, keyed by Client Identifier: their subscriptions, their QoS 2 identifiers, and their messages that are not completely
// acknowledged or not yet sent. A store is any type that satisfies the concept below. The check is at compile time: the broker calls the type's
// members by name, with no virtual call. A type that misses one of them, or returns another type from one, does not satisfy the concept.
//
// A session is named by a handle, a std::size_t that the store gives at Create. The handle is valid until Discard of that session. The broker keeps the
// handle of each connection that has a stored session, and it finds a session again with Find.
//
// BrokerSessionStore<S> has these members:
//   static constexpr bool keepsSession            false or true, see rule 1. It is a constant, so the broker chooses at compile time.
// With keepsSession true, also:
//   Find(clientIdentifier) const                  the handle of the session of the Client Identifier, or nothing when there is none. Returns
//                                                 std::optional<std::size_t>.
//   Create(clientIdentifier)                      an empty session for the Client Identifier. Returns Result<std::size_t>, the handle or an error.
//   Discard(session)                              frees the session and all it holds, subscriptions, identifiers and messages. Returns void.
//   AddSubscription(session, filter, granted)     takes a subscription, or replaces the one with the same filter. Returns ResultStatus.
//   RemoveSubscription(session, filter)           removes the subscription with the filter, when there is one. Returns void.
//   ForEachSubscription(session, visit) const     calls visit(std::string_view filter, QualityOfService granted) for each subscription, in the
//                                                 order of rule 6. Returns void.
//   HoldInbound(session, packetIdentifier)        holds a QoS 2 identifier that was received and whose PUBREL has not come. Returns ResultStatus.
//   ReleaseInbound(session, packetIdentifier)     frees the identifier, when the session holds it. Returns void.
//   IsInboundHeld(session, packetIdentifier) const  true while the session holds the identifier. Returns bool.
//   ForEachInbound(session, visit) const          calls visit(uint16 packetIdentifier) for each held identifier. Returns void. The broker
//                                                 restores the held identifiers with it, since a store that holds them must list them. This is
//                                                 one member more than the list of issue #163, and the broker needs it for the restore.
//   AddMessage(session, message)                  takes a copy of a queued message at the end of the session's order. Returns ResultStatus.
//   GetMessageCount(session) const                the number of messages the session holds. Returns std::size_t.
//   GetMessage(session, messageHandle) const      the message at messageHandle, for a handle below GetMessageCount(). Returns BrokerMessage.
//   MarkMessageSent(session, messageHandle, packetIdentifier, state)  takes a queued message to a sent state, with its identifier. Returns ResultStatus.
//   GetMessageState(session, packetIdentifier) const  the state of the message that holds the identifier, or nothing. Returns
//                                                 std::optional<BrokerMessageState>.
//   SetMessageState(session, packetIdentifier, state)  changes the state of the message that holds the identifier. Returns void.
//   RemoveMessage(session, packetIdentifier)      frees the message that holds the identifier, when one does. Returns void.
//   GetInFlightMessageCount(session) const       the number of messages that are not queued. Returns std::size_t.
//   ForEachSession(visit) const                   calls visit(std::size_t session, std::string_view clientIdentifier) for each session in use. Returns
//                                                 void. The broker routes the messages to the sessions that are not connected with it (rule 14).
//   keepsLastSeen                                 static constexpr bool, required with keepsSession true. True when the store keeps the last-seen
//                                                 time of each session (rule 18). A store with false keeps no time, and SessionExpiry() refuses it.
//   GetLastSeen(session) const                    the clock time in ms that the session was last seen at, as SetLastSeen gave it. Returns uint32.
//   SetLastSeen(session, timeMs)                  sets that time. Returns void. A handle that is not in use does nothing.
//
// The rules, one by one:
//   1. keepsSession false means the store holds nothing, and the broker never calls its members: a Clean Session 0 client gets Session Present 0,
//      and nothing is kept (MQTT 3.2.2.2). NoBrokerSessionStore.h is that store. keepsSession true means the broker keeps the session of a Clean
//      Session 0 client across its close, and resumes it on the next CONNECT with Clean Session 0 (MQTT-3.1.2-4 and MQTT-3.2.2-2). A CONNECT with
//      Clean Session 1 discards the stored session (MQTT-3.1.2-6). MemoryBrokerSessionStore.h is a store that keeps the sessions.
//   2. What a session keeps: its Client Identifier, its subscriptions with the QoS granted for each (section 3.1.2.4), the QoS 2 identifiers that
//      it received and has not released (section 4.3.3), and its messages (rules 10 to 16). Part A kept the first three.
//   3. There is at most one session for each Client Identifier. Find returns its handle, and it returns nothing for an identifier that holds none.
//   4. Create makes an empty session for an identifier that holds none, and returns its handle. It never returns a handle that is in use: a handle is
//      free again only after Discard of its session (rule 5). It returns filled when the store has no free session, invalidParameter for an empty
//      identifier or one that a session already holds, and outOfRange for an identifier longer than the store holds. It keeps nothing when it fails.
//   5. A handle is valid from Create, or from Find, until Discard of its session. Discard frees the session and everything it holds. Discard of a
//      handle that is not in use does nothing. The other members return invalidParameter, or do nothing, for a handle that is not in use.
//   6. ForEachSubscription visits each subscription of the session once, in the order of their first AddSubscription. A replacement keeps the place
//      of the subscription it replaces, and RemoveSubscription keeps the order of the others.
//   7. AddSubscription replaces the granted QoS of a subscription whose filter is identical (MQTT-3.8.4-3), and it always has room for that, since it
//      takes no new entry. A new filter returns filled when the session has no room, and outOfRange when the filter is longer than the store holds.
//      It keeps nothing when it fails, so the caller can remove the filter from its own table (Broker.h, Sessions).
//   8. HoldInbound returns invalidParameter for identifier 0 and for an identifier that the session holds, since the broker holds only the new ones,
//      and filled when the session has no room for a new one. IsInboundHeld is false for 0. ReleaseInbound frees a held identifier, and nothing else.
//   9. The store keeps what rules 2 to 16 give across a reboot, when it is held in non-volatile memory. The broker finds each session again with Find
//      after a reboot, so the handles need not be the ones of the run before. A store in RAM keeps nothing across a reboot, and that is its own choice:
//      the broker does not check it.
//  10. The messages of a session are the outbound QoS 1 and QoS 2 messages that the broker sent and did not completely acknowledge, and the ones that
//      are pending transmission (MQTT 3.1.1 section 3.1.2.4). QoS 0 messages are optional there, and the broker never stores one: AddMessage returns
//      invalidParameter for a message at QoS 0. A message holds a copy of its topic and its payload (section 4.4 resends the message, and the
//      publisher's buffer is gone by then), the QoS, the RETAIN flag, its Packet Identifier, and its state:
//        queued              waiting to be sent, with identifier 0 (the broker takes an identifier when it sends it, section 2.3.1)
//        awaitingAcknowledge sent at QoS 1, waiting for its PUBACK (section 4.3.2)
//        awaitingReceived    sent at QoS 2, waiting for its PUBREC (section 4.3.3)
//        awaitingComplete    its PUBREC came and its PUBREL is sent, waiting for its PUBCOMP (section 4.3.3)
//  11. AddMessage copies the topic and the payload, and keeps the message at the end of the session's order. It takes a message that is queued, with
//      identifier 0, and returns invalidParameter for a handle that is not in use, a QoS 0 message, or a message that is not queued. It returns outOfRange
//      when the topic and the payload together are larger than the store holds for one session, and that is checked first, since such a message never
//      fits. It returns filled when the session has no room for one more message, or no room for its bytes, and it keeps nothing when it fails.
//  12. The messages of a session are kept in the order they were added (section 4.6). GetMessage gives them in that order. RemoveMessage keeps the
//      order of the others. A store that cannot check the order of its own messages documents it in its header, as this rule does. A store that can,
//      such as MemoryBrokerSessionStore.h, keeps it.
//  13. The message handle of GetMessage is the position of the message in the order of rule 12, from 0 to GetMessageCount() minus 1. A handle is valid
//      until the next AddMessage, RemoveMessage or Discard of the session. MarkMessageSent and SetMessageState do not move a message, so their handles
//      stay valid. GetMessage gives an empty message for a handle that is not below the count. Its topic and payload are views of the store, valid as the
//      rule above says, so the broker writes them before it changes the store.
//  14. MarkMessageSent takes a queued message to awaitingAcknowledge, for a QoS 1 message, or to awaitingReceived, for a QoS 2 message, with its identifier.
//      It returns invalidParameter for a handle that is not in use or not below the count, for a message that is not queued, for any other state, for
//      identifier 0, and for an identifier that another message in the session holds. Identifier 0 is the queued state, so it is never held (MQTT-2.3.1-1).
//  15. GetMessageState, SetMessageState and RemoveMessage find a message by its identifier. Identifier 0 finds nothing, so a queued message is never
//      found, and an identifier that is not held is nothing for GetMessageState and does nothing for the others. SetMessageState with the queued state
//      does nothing, since a sent message is never queued again. The identifiers that the messages hold are unique in the session (MQTT-2.3.1-3).
//  16. Discard frees the messages of the session with the subscriptions and the identifiers, and a handle that is reused starts with none. GetInFlightMessageCount
//      counts the messages that are not queued, which are the ones the broker's window holds after a restore (Broker.h, Sessions).
//  17. ForEachSession visits each session in use once, in the order of the handles, with its handle and its Client Identifier (rule 3). The broker uses it to
//      route a message to the sessions that are not connected (Broker.h, Sessions). A session is offline when no connected client holds its identifier.
//  18. The last-seen time of a session is the broker's clock time in ms, which the broker gives with SetLastSeen at Create, at each resume, and at each
//      close of a Clean Session 0 connection (Broker.h, Sessions). The broker reads it with GetLastSeen to expire an offline session that has been idle
//      for the SessionExpiry() time. A store that keeps it across a reboot keeps the value, as rule 9 says for the rest. The broker's clock starts again
//      at a reboot, so the time after a reboot is the application's concern: it may call SetLastSeen for each session after boot, through
//      GetSessionStore(), with the time it chooses (Broker.h, Sessions). A store with keepsLastSeen false keeps no time, and GetLastSeen gives 0.
//
// A user's store is a class with these members, written the same way as MemoryBrokerSessionStore.h. The broker holds the store by value and builds it
// with no argument, so the storage that the store uses is reached through a static object, not through a constructor argument:
//
//   class FlashBrokerSessionStore {
//   public:
//       static constexpr bool keepsSession = true;
//       static constexpr bool keepsLastSeen = true;
//
//       std::optional<std::size_t> Find(std::string_view clientIdentifier) const { ... }
//       Result<std::size_t> Create(std::string_view clientIdentifier) { ... }
//       void Discard(std::size_t session) { ... }
//       ResultStatus AddSubscription(std::size_t session, std::string_view filter, Mqtt::QualityOfService granted) { ... }
//       void RemoveSubscription(std::size_t session, std::string_view filter) { ... }
//       template <typename Visitor>
//       void ForEachSubscription(std::size_t session, Visitor&& visit) const { ... }
//       ResultStatus HoldInbound(std::size_t session, uint16 packetIdentifier) { ... }
//       void ReleaseInbound(std::size_t session, uint16 packetIdentifier) { ... }
//       bool IsInboundHeld(std::size_t session, uint16 packetIdentifier) const { ... }
//       template <typename Visitor>
//       void ForEachInbound(std::size_t session, Visitor&& visit) const { ... }
//       ResultStatus AddMessage(std::size_t session, const Mqtt::BrokerMessage& message) { ... }
//       std::size_t GetMessageCount(std::size_t session) const { ... }
//       Mqtt::BrokerMessage GetMessage(std::size_t session, std::size_t messageHandle) const { ... }
//       ResultStatus MarkMessageSent(std::size_t session, std::size_t messageHandle, uint16 packetIdentifier, Mqtt::BrokerMessageState state) { ... }
//       std::optional<Mqtt::BrokerMessageState> GetMessageState(std::size_t session, uint16 packetIdentifier) const { ... }
//       void SetMessageState(std::size_t session, uint16 packetIdentifier, Mqtt::BrokerMessageState state) { ... }
//       void RemoveMessage(std::size_t session, uint16 packetIdentifier) { ... }
//       std::size_t GetInFlightMessageCount(std::size_t session) const { ... }
//       template <typename Visitor>
//       void ForEachSession(Visitor&& visit) const { ... }
//       uint32 GetLastSeen(std::size_t session) const { ... }
//       void SetLastSeen(std::size_t session, uint32 timeMs) { ... }
//   };
//
//   static_assert(Mqtt::BrokerSessionStore<FlashBrokerSessionStore>);
//
// The store is given to the broker by the builder's SessionStore<Store>() (BrokerBuilder.h). The templates ForEachSubscription, ForEachInbound and
// ForEachSession take any visitor, so the concept checks them with a function pointer of the visitor's signature, as the members are used.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt {


// The state of a message of a session (rule 10). The enumeration is one byte, so a message costs one byte of state.
enum class BrokerMessageState : uint8 {
	queued,
	awaitingAcknowledge,
	awaitingReceived,
	awaitingComplete
};


// One message of a session, as AddMessage takes it and GetMessage returns it (rule 10). AddMessage takes a queued message, and it ignores messageHandle.
// GetMessage fills messageHandle with the position of the message (rule 13), and its topic and payload are views of the store, valid as rule 13 says.
struct BrokerMessage {
	std::size_t messageHandle = 0U;
	uint16 packetIdentifier = 0U;
	QualityOfService quality = QualityOfService::AtLeastOnce;
	BrokerMessageState state = BrokerMessageState::queued;
	bool retain = false;
	std::string_view topic;
	std::span<const uint8> payload;
};


template <typename S>
concept BrokerSessionStore = requires {
	requires std::same_as<decltype(S::keepsSession), const bool>;
} && (!S::keepsSession || requires(S& store, const S& view, std::string_view clientIdentifier, std::size_t session, std::string_view filter,
		QualityOfService granted, uint16 packetIdentifier, void (*visit)(std::string_view, QualityOfService), void (*visitInbound)(uint16),
		void (*visitSession)(std::size_t, std::string_view), const BrokerMessage& message, std::size_t messageHandle, BrokerMessageState state,
		uint32 timeMs) {
	requires std::same_as<decltype(S::keepsLastSeen), const bool>;
	{ view.GetLastSeen(session) } -> std::same_as<uint32>;
	{ store.SetLastSeen(session, timeMs) } -> std::same_as<void>;
	{ view.Find(clientIdentifier) } -> std::same_as<std::optional<std::size_t>>;
	{ store.Create(clientIdentifier) } -> std::same_as<Result<std::size_t>>;
	{ store.Discard(session) } -> std::same_as<void>;
	{ store.AddSubscription(session, filter, granted) } -> std::same_as<ResultStatus>;
	{ store.RemoveSubscription(session, filter) } -> std::same_as<void>;
	{ view.ForEachSubscription(session, visit) } -> std::same_as<void>;
	{ store.HoldInbound(session, packetIdentifier) } -> std::same_as<ResultStatus>;
	{ store.ReleaseInbound(session, packetIdentifier) } -> std::same_as<void>;
	{ view.IsInboundHeld(session, packetIdentifier) } -> std::same_as<bool>;
	{ view.ForEachInbound(session, visitInbound) } -> std::same_as<void>;
	{ store.AddMessage(session, message) } -> std::same_as<ResultStatus>;
	{ view.GetMessageCount(session) } -> std::same_as<std::size_t>;
	{ view.GetMessage(session, messageHandle) } -> std::same_as<BrokerMessage>;
	{ store.MarkMessageSent(session, messageHandle, packetIdentifier, state) } -> std::same_as<ResultStatus>;
	{ view.GetMessageState(session, packetIdentifier) } -> std::same_as<std::optional<BrokerMessageState>>;
	{ store.SetMessageState(session, packetIdentifier, state) } -> std::same_as<void>;
	{ store.RemoveMessage(session, packetIdentifier) } -> std::same_as<void>;
	{ view.GetInFlightMessageCount(session) } -> std::same_as<std::size_t>;
	{ view.ForEachSession(visitSession) } -> std::same_as<void>;
});


}
