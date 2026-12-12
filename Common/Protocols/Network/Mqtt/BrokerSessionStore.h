#pragma once
// The session store of the MQTT broker (MQTT 3.1.1 sections 3.1.2.4, 3.2.2.2, 4.1 and 4.3.3). It keeps the state of the Clean Session 0 clients between
// their connections, keyed by Client Identifier. A store is any type that satisfies the concept below. The check is at compile time: the broker calls
// the type's members by name, with no virtual call. A type that misses one of them, or returns another type from one, does not satisfy the concept.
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
//   Discard(session)                              frees the session and all it holds. Returns void.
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
//
//   PART B (issue #163): the message members are added here, with their own rules: the outbound messages in flight, the copies of their topics and
//   payloads, and their states. Part A keeps no message, so the broker never calls a message member yet.
//
// The rules, one by one:
//   1. keepsSession false means the store holds nothing, and the broker never calls its members: a Clean Session 0 client gets Session Present 0,
//      and nothing is kept (MQTT 3.2.2.2). NoBrokerSessionStore.h is that store. keepsSession true means the broker keeps the session of a Clean
//      Session 0 client across its close, and resumes it on the next CONNECT with Clean Session 0 (MQTT-3.1.2-4 and MQTT-3.2.2-2). A CONNECT with
//      Clean Session 1 discards the stored session (MQTT-3.1.2-6). MemoryBrokerSessionStore.h is a store that keeps the sessions.
//   2. What a session keeps: its Client Identifier, its subscriptions with the QoS granted for each (section 3.1.2.4), and the QoS 2 identifiers that
//      it received and has not released (section 4.3.3). In this part that is all. The message members of part B are added to the list above.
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
//   9. The store keeps what rules 2 to 8 give across a reboot, when it is held in non-volatile memory. The broker finds each session again with Find
//      after a reboot, so the handles need not be the ones of the run before. A store in RAM keeps nothing across a reboot, and that is its own choice:
//      the broker does not check it.
//
// A user's store is a class with these members, written the same way as MemoryBrokerSessionStore.h. The broker holds the store by value and builds it
// with no argument, so the storage that the store uses is reached through a static object, not through a constructor argument:
//
//   class FlashBrokerSessionStore {
//   public:
//       static constexpr bool keepsSession = true;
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
//   };
//
//   static_assert(Mqtt::BrokerSessionStore<FlashBrokerSessionStore>);
//
// The store is given to the broker by the builder's SessionStore<Store>() (BrokerBuilder.h). The templates ForEachSubscription and ForEachInbound
// take any visitor, so the concept checks them with a function pointer of the visitor's signature, as the members are used.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <optional>
#include <string_view>


namespace Mqtt {


template <typename S>
concept BrokerSessionStore = requires {
	requires std::same_as<decltype(S::keepsSession), const bool>;
} && (!S::keepsSession || requires(S& store, const S& view, std::string_view clientIdentifier, std::size_t session, std::string_view filter,
	QualityOfService granted, uint16 packetIdentifier, void (*visit)(std::string_view, QualityOfService), void (*visitInbound)(uint16)) {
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
	// PART B (issue #163): the message members are required here.
});


}
