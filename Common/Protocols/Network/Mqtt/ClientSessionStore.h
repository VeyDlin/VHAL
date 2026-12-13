#pragma once
// The session store of the MQTT client (MQTT 3.1.1 sections 4.3 and 4.4): the state of each QoS 1 and QoS 2 PUBLISH that waits for its
// acknowledgement, and the Packet Identifiers of the inbound QoS 2 PUBLISH packets that wait for their PUBREL. A store is any type that
// satisfies the concept below. The check is at compile time: the client calls the type's members by name, with no virtual call. A type that
// misses one of them, or returns another type from one, does not satisfy the concept.
//
// ClientSessionStore<S> has these members:
//   AddOutbound(entry)                    takes an entry for a PUBLISH that is about to be sent at QoS 1 or QoS 2. Returns ResultStatus.
//   AddOutboundWithProperties(entry, block)  the MQTT 5.0 form of AddOutbound, for a PUBLISH whose property block is block (Property Length and
//                                         the properties). The stored payload is block followed by entry.payload, so a resend reads the same form.
//                                         The client calls it only under MQTT 5.0, and a store used there must have it. Returns ResultStatus.
//   GetOutboundState(identifier) const    the state of the entry that holds identifier, or nothing when none does. Returns
//                                         std::optional<OutboundState>.
//   SetOutboundState(identifier, state)   changes the state of the entry that holds identifier. Returns void.
//   RemoveOutbound(identifier)            frees the entry that holds identifier, when one does. Returns void.
//   GetOutboundCount() const              the number of outbound entries held. Returns std::size_t.
//   GetOutbound(index) const              the entry at index, for index below GetOutboundCount(). Returns OutboundEntry.
//   AddInbound(identifier)                takes an identifier of an inbound QoS 2 PUBLISH. Returns ResultStatus.
//   HasInbound(identifier) const          true while identifier is held. Returns bool.
//   RemoveInbound(identifier)             frees identifier, when one holds it. Returns void.
//   Clear()                               removes every outbound and inbound entry. Returns void.
//   static constexpr bool keepsSession    false or true, see the rules below. It is a constant, so the client chooses at compile time.
//   GetIdentity() const                   only with keepsSession true: the identity key of the kept session (rule 8). Returns uint32.
//   SetIdentity(key)                      only with keepsSession true: keeps the identity key. Returns void.
//
// The rules, one by one:
//   1. An outbound entry is identified by its Packet Identifier, and identifier 0 is not one (MQTT 3.1.1 section 2.3.1). AddOutbound
//      returns invalidParameter, and keeps nothing, for identifier 0 and for an identifier that an entry already holds.
//   2. AddOutbound returns filled when the store has no room for the entry, and keeps nothing. A store that keeps copies of the topic and the
//      payload returns outOfRange when either is larger than it holds, and keeps nothing; that is checked first. A store that keeps no copies
//      ignores the topic and the payload.
//   3. The outbound entries are kept in the order they were added. GetOutbound(index) gives them in that order, for index from 0 to
//      GetOutboundCount() minus 1, and RemoveOutbound keeps the order of the others. A resend after a reconnect sends them in this order
//      (MQTT 3.1.1 section 4.6). GetOutbound returns an entry whose topic and payload are empty when the store keeps no copies, and an empty
//      entry for an index that is not below GetOutboundCount().
//   4. The state of an entry is one of the OutboundState values. A store that keeps no QoS 2 state may hold only AwaitingAcknowledge, which
//      is the state of every QoS 1 entry; the client never sets another state on such a store.
//   5. The views of GetOutbound are valid until the next change of the store (AddOutbound, SetOutboundState, RemoveOutbound, AddInbound,
//      RemoveInbound or Clear).
//   6. AddInbound returns invalidParameter for identifier 0 and for an identifier that is held, and filled when the store has no room for a new
//      one. HasInbound is false for 0. The client calls HasInbound first, so a resend of a held identifier is not added again (MQTT 3.1.1
//      section 4.3.3).
//   7. keepsSession false means the session ends with the connection. The client then reports each outbound entry with noConnection, in the
//      order of rule 3, and calls Clear, at every close (MQTT 3.1.1 section 4.1). keepsSession true means the session is kept across a
//      close, but only when the connection had Clean Session 0 (MQTT 3.1.1 section 3.1.2.4). With Clean Session 1 the client reports and
//      clears the store, as it does for keepsSession false. On a Connect with Clean Session 0, the client resumes the session when the
//      CONNACK has Session Present 1, and it discards the kept entries when Session Present is 0 (Client.h, Connect). MemorySessionStore.h
//      is a store that keeps the session.
//   8. A store that keeps the session also keeps an identity key: a hash of the host, the port, the Client Identifier and the User Name of the
//      Connect that made the session (Client.h, SessionKey). Before each CONNECT the client compares the key of the new Connect with
//      GetIdentity, discards the kept session when they differ, and then calls SetIdentity. So a session is resent only to the server and the
//      identity that had it. Clear does not have to reset the key. A store that survives a reboot keeps the key with the entries, and a new
//      store starts with key 0.
//
// A user's store is a class with these members, written the same way as ConnectionSessionStore.h. The members are not virtual, so the type is
// used as a template argument and no base class is needed:
//
//   class FlashSessionStore {
//   public:
//       static constexpr bool keepsSession = false;
//
//       ResultStatus AddOutbound(const Mqtt::OutboundEntry& entry) { ... }
//       std::optional<Mqtt::OutboundState> GetOutboundState(uint16 packetIdentifier) const { ... }
//       void SetOutboundState(uint16 packetIdentifier, Mqtt::OutboundState state) { ... }
//       void RemoveOutbound(uint16 packetIdentifier) { ... }
//       std::size_t GetOutboundCount() const { ... }
//       Mqtt::OutboundEntry GetOutbound(std::size_t index) const { ... }
//       ResultStatus AddInbound(uint16 packetIdentifier) { ... }
//       bool HasInbound(uint16 packetIdentifier) const { ... }
//       void RemoveInbound(uint16 packetIdentifier) { ... }
//       void Clear() { ... }
//   };
//
//   static_assert(Mqtt::ClientSessionStore<FlashSessionStore>);
//
// The store is given to the client by the builder's SessionStore<Store>() (ClientBuilder.h). With a store of its own, the builder's
// QualityOfService() inFlight argument is ignored: the store's own capacity rules apply. A store of its own is used only by the QoS 1 and
// QoS 2 modules, so QualityOfService() must be above AtMostOnce, or the build fails.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <concepts>
#include <cstddef>
#include <optional>
#include <span>
#include <string_view>


namespace Mqtt {


// What an outbound entry waits for. A QoS 1 entry waits for its PUBACK (MQTT 3.1.1 section 3.4), so it is AwaitingAcknowledge. A QoS 2 entry
// waits for its PUBREC (section 3.5), which is AwaitingReceived. After the PUBREL that answers the PUBREC, it waits for its PUBCOMP (section
// 3.7), which is AwaitingComplete (section 4.3.3). The enumeration is one byte, so an entry costs one byte of state.
enum class OutboundState : uint8 {
	AwaitingAcknowledge,
	AwaitingReceived,
	AwaitingComplete
};


// One outbound entry, as AddOutbound takes it and GetOutbound returns it. The views are valid as the store's rules say (rule 5).
struct OutboundEntry {
	uint16 packetIdentifier = 0U;
	QualityOfService quality = QualityOfService::AtMostOnce;
	OutboundState state = OutboundState::AwaitingAcknowledge;
	bool retain = false;
	std::string_view topic;
	std::span<const uint8> payload;
};


template <typename S>
concept ClientSessionStore = requires(S& store, const S& view, const OutboundEntry& entry, uint16 packetIdentifier, OutboundState state, std::size_t index) {
	{ store.AddOutbound(entry) } -> std::same_as<ResultStatus>;
	{ view.GetOutboundState(packetIdentifier) } -> std::same_as<std::optional<OutboundState>>;
	{ store.SetOutboundState(packetIdentifier, state) } -> std::same_as<void>;
	{ store.RemoveOutbound(packetIdentifier) } -> std::same_as<void>;
	{ view.GetOutboundCount() } -> std::same_as<std::size_t>;
	{ view.GetOutbound(index) } -> std::same_as<OutboundEntry>;
	{ store.AddInbound(packetIdentifier) } -> std::same_as<ResultStatus>;
	{ view.HasInbound(packetIdentifier) } -> std::same_as<bool>;
	{ store.RemoveInbound(packetIdentifier) } -> std::same_as<void>;
	{ store.Clear() } -> std::same_as<void>;
} && requires {
	requires std::same_as<decltype(S::keepsSession), const bool>;
} && (!S::keepsSession || requires(S& store, const S& view, uint32 key) {
	{ view.GetIdentity() } -> std::same_as<uint32>;
	{ store.SetIdentity(key) } -> std::same_as<void>;
});


// A store that an MQTT 5.0 client can use: a ClientSessionStore with AddOutboundWithProperties too. The 3.1.1 client never calls that member, so
// a store written for 3.1.1 still satisfies ClientSessionStore; ClientBuilder::Check refuses it for Version5() with a message.
template <typename S>
concept ClientSessionStoreVersion5 = ClientSessionStore<S> && requires(S& store, const OutboundEntry& entry, std::span<const uint8> block) {
	{ store.AddOutboundWithProperties(entry, block) } -> std::same_as<ResultStatus>;
};


}
