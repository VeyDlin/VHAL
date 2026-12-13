#pragma once
// The default session store of the MQTT client (ClientSessionStore.h): the QoS 1 and QoS 2 state of one connection, in fixed arrays, with no copies
// of the topics and payloads. Its keepsSession is false, so the session ends with the connection: the client reports each outbound entry with
// noConnection at a close and clears the store (MQTT 3.1.1 section 4.1). Nothing is allocated, and no exception is thrown.
//
// The arrays are sized by the two counts, which the client takes from its builder: OutboundCount is the QualityOfService inFlight count of the
// QoS 1 module, and InboundCount is the same count when the QoS 2 module is built, and 0 otherwise. The sizes are these:
//   the outbound identifiers   2 bytes each, OutboundCount of them;
//   the outbound states        1 byte each, OutboundCount of them, only when InboundCount is not 0, that is with the QoS 2 module. Without
//                              it every entry is AwaitingAcknowledge, which is the only state of a QoS 1 entry, so no state takes RAM;
//   the inbound identifiers    2 bytes each, InboundCount of them.
// A part with a count of 0 has no member, so a store with both counts at 0 is an empty class, and the client that holds it has no store in RAM.
//
// The outbound entries are kept dense, in the order they were added: the first entries are in use, and the identifier 0 marks a free entry.
// RemoveOutbound moves the later entries down one place, so the order is kept without a counter (ClientSessionStore.h, rule 3). The inbound
// identifiers are unordered, and a free one is 0.
#include <Protocols/Network/Mqtt/ClientSessionStore.h>
#include <Protocols/Network/Mqtt/Packet.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <optional>


namespace Mqtt {


// The state of each outbound entry, as one byte per entry. It is present only when the state array is built (see the header comment).
template <std::size_t Count, bool statesBuilt>
struct ConnectionStates {
	std::array<OutboundState, Count> values{};


	OutboundState Get(std::size_t index) const {
		return values[index];
	}


	void Set(std::size_t index, OutboundState state) {
		values[index] = state;
	}
};


// Without the state array, every entry is AwaitingAcknowledge, and a Set has nothing to keep.
template <std::size_t Count>
struct ConnectionStates<Count, false> {
	OutboundState Get(std::size_t) const {
		return OutboundState::AwaitingAcknowledge;
	}


	void Set(std::size_t, OutboundState) {
	}
};


// The outbound entries: the Packet Identifiers in the order they were added, dense from index 0, and the state of each one when the state array
// is built. A slot is free when its identifier is 0.
template <std::size_t Count, bool statesBuilt>
struct ConnectionOutboundTable {
	std::array<uint16, Count> identifiers{};
	[[no_unique_address]] ConnectionStates<Count, statesBuilt> states{};


	// The index of the entry that holds identifier, or Count when none does. The identifier 0 is never held, so it finds nothing.
	std::size_t FindSlot(uint16 identifier) const {
		if (identifier == 0U) {
			return Count;
		}

		for (std::size_t index = 0U; index < Count; index++) {
			if (identifiers[index] == identifier) {
				return index;
			}
		}

		return Count;
	}


	// The number of entries in use. They are the first ones, so this is the index of the first free slot.
	std::size_t CountSlots() const {
		std::size_t count = 0U;
		while (count < Count && identifiers[count] != 0U) {
			count++;
		}

		return count;
	}


	// Puts a new entry at index, which is the count of the entries (the first free slot).
	void PutSlot(std::size_t index, uint16 identifier, OutboundState state) {
		identifiers[index] = identifier;
		states.Set(index, state);
	}


	// Removes the entry at index. The later entries move down one place, so the order of the others is kept.
	void EraseSlot(std::size_t index) {
		for (std::size_t position = index; position + 1U < Count; position++) {
			identifiers[position] = identifiers[position + 1U];
			states.Set(position, states.Get(position + 1U));
		}

		identifiers[Count - 1U] = 0U;
	}


	uint16 SlotIdentifier(std::size_t index) const {
		return identifiers[index];
	}


	OutboundState SlotState(std::size_t index) const {
		return states.Get(index);
	}


	void SetSlotState(std::size_t index, OutboundState state) {
		states.Set(index, state);
	}


	void ClearSlots() {
		identifiers.fill(0U);
	}
};


// The outbound table of a store with no outbound entries: it has no member, and each call does nothing and finds nothing.
template <bool statesBuilt>
struct ConnectionOutboundTable<0U, statesBuilt> {
	std::size_t FindSlot(uint16) const {
		return 0U;
	}


	std::size_t CountSlots() const {
		return 0U;
	}


	void PutSlot(std::size_t, uint16, OutboundState) {
	}


	void EraseSlot(std::size_t) {
	}


	uint16 SlotIdentifier(std::size_t) const {
		return 0U;
	}


	OutboundState SlotState(std::size_t) const {
		return OutboundState::AwaitingAcknowledge;
	}


	void SetSlotState(std::size_t, OutboundState) {
	}


	void ClearSlots() {
	}
};


// The inbound identifiers of QoS 2: the PUBLISH packets of the server that were answered with PUBREC, and whose PUBREL has not come. A free slot
// is 0. The order does not matter.
template <std::size_t Count>
struct ConnectionInboundTable {
	std::array<uint16, Count> identifiers{};


	// The index of the slot that holds identifier, or Count when none does. The identifier 0 is never held.
	std::size_t FindInboundSlot(uint16 identifier) const {
		if (identifier == 0U) {
			return Count;
		}

		for (std::size_t index = 0U; index < Count; index++) {
			if (identifiers[index] == identifier) {
				return index;
			}
		}

		return Count;
	}


	// The index of a free slot, or Count when every slot is in use.
	std::size_t FindFreeInboundSlot() const {
		for (std::size_t index = 0U; index < Count; index++) {
			if (identifiers[index] == 0U) {
				return index;
			}
		}

		return Count;
	}


	void PutInboundSlot(std::size_t index, uint16 identifier) {
		identifiers[index] = identifier;
	}


	void ClearInboundSlots() {
		identifiers.fill(0U);
	}
};


// The inbound table of a store with no inbound identifiers: it has no member, and it has no room.
template <>
struct ConnectionInboundTable<0U> {
	std::size_t FindInboundSlot(uint16) const {
		return 0U;
	}


	std::size_t FindFreeInboundSlot() const {
		return 0U;
	}


	void PutInboundSlot(std::size_t, uint16) {
	}


	void ClearInboundSlots() {
	}
};


// The default store. The two tables are its bases, not members, so a store with both counts at 0 has no data member at all and is an empty
// class. The bases are private: the store's public members are the concept's.
template <std::size_t OutboundCount, std::size_t InboundCount>
class ConnectionSessionStore : private ConnectionOutboundTable<OutboundCount, InboundCount != 0U>, private ConnectionInboundTable<InboundCount> {
public:
	// The session ends with the connection (ClientSessionStore.h, rule 7).
	static constexpr bool keepsSession = false;

	// The number of inbound QoS 2 identifiers the store holds. A 5.0 client sends it as its Receive Maximum (MQTT 5.0 section 3.1.2.11.3).
	static constexpr std::size_t inboundCapacity = InboundCount;


	// Takes an outbound entry at the end of the order. Identifier 0 and an identifier that is held return invalidParameter, and a full store
	// returns filled. The topic and the payload are not kept.
	ResultStatus AddOutbound(const OutboundEntry& entry) {
		if (entry.packetIdentifier == 0U || this->FindSlot(entry.packetIdentifier) != OutboundCount) {
			return ResultStatus::invalidParameter;
		}

		std::size_t index = this->CountSlots();
		if (index == OutboundCount) {
			return ResultStatus::filled;
		}

		this->PutSlot(index, entry.packetIdentifier, entry.state);
		return ResultStatus::ok;
	}


	// The MQTT 5.0 form of AddOutbound. The property block is not kept either, since the store keeps no copies of the message.
	ResultStatus AddOutboundWithProperties(const OutboundEntry& entry, std::span<const uint8> propertyBlock) {
		(void)propertyBlock;
		return AddOutbound(entry);
	}


	std::optional<OutboundState> GetOutboundState(uint16 packetIdentifier) const {
		std::size_t index = this->FindSlot(packetIdentifier);
		if (index == OutboundCount) {
			return std::nullopt;
		}

		return this->SlotState(index);
	}


	void SetOutboundState(uint16 packetIdentifier, OutboundState state) {
		std::size_t index = this->FindSlot(packetIdentifier);
		if (index != OutboundCount) {
			this->SetSlotState(index, state);
		}
	}


	void RemoveOutbound(uint16 packetIdentifier) {
		std::size_t index = this->FindSlot(packetIdentifier);
		if (index != OutboundCount) {
			this->EraseSlot(index);
		}
	}


	std::size_t GetOutboundCount() const {
		return this->CountSlots();
	}


	// The entry at index, in the order of AddOutbound. Its quality is the one that its state implies: a QoS 1 entry is AwaitingAcknowledge, and a
	// QoS 2 entry is one of the other two. The topic, the payload and retain are empty, since the store keeps none of them. An index that is not
	// below the count gives an empty entry.
	OutboundEntry GetOutbound(std::size_t index) const {
		OutboundEntry entry;
		if (index < this->CountSlots()) {
			entry.packetIdentifier = this->SlotIdentifier(index);
			entry.state = this->SlotState(index);
			entry.quality = entry.state == OutboundState::AwaitingAcknowledge ? QualityOfService::AtLeastOnce : QualityOfService::ExactlyOnce;
		}

		return entry;
	}


	// Takes an identifier of an inbound QoS 2 PUBLISH. Identifier 0 and an identifier that is held return invalidParameter, and a full store returns
	// filled.
	ResultStatus AddInbound(uint16 packetIdentifier) {
		if (packetIdentifier == 0U || this->FindInboundSlot(packetIdentifier) != InboundCount) {
			return ResultStatus::invalidParameter;
		}

		std::size_t index = this->FindFreeInboundSlot();
		if (index == InboundCount) {
			return ResultStatus::filled;
		}

		this->PutInboundSlot(index, packetIdentifier);
		return ResultStatus::ok;
	}


	bool HasInbound(uint16 packetIdentifier) const {
		return this->FindInboundSlot(packetIdentifier) != InboundCount;
	}


	void RemoveInbound(uint16 packetIdentifier) {
		std::size_t index = this->FindInboundSlot(packetIdentifier);
		if (index != InboundCount) {
			this->PutInboundSlot(index, 0U);
		}
	}


	void Clear() {
		this->ClearSlots();
		this->ClearInboundSlots();
	}
};


static_assert(ClientSessionStore<ConnectionSessionStore<4U, 4U>>, "MQTT: ConnectionSessionStore must satisfy Mqtt::ClientSessionStore");
static_assert(ClientSessionStore<ConnectionSessionStore<4U, 0U>>, "MQTT: ConnectionSessionStore without inbound must satisfy Mqtt::ClientSessionStore");
static_assert(ClientSessionStore<ConnectionSessionStore<0U, 0U>>, "MQTT: the empty ConnectionSessionStore must satisfy Mqtt::ClientSessionStore");


}
