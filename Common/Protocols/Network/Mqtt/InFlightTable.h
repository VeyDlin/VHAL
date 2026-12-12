#pragma once
// The tables of the MQTT client's QoS 1 and QoS 2 modules (MQTT 3.1.1 sections 2.3.1, 4.3.2 and 4.3.3). The outbound table holds the Packet
// Identifier of each PUBLISH at QoS 1 or QoS 2 that is waiting for its acknowledgement, and the delivery handler that reports the outcome of each
// one. An entry is in use while its identifier is not 0, because 0 is not a Packet Identifier (section 2.3.1). In a client built with QoS 2 each
// entry also has a state, one byte, which says what the entry waits for (InFlightState). The states are a separate array, and they exist only
// with the QoS 2 module, so a table of QoS 1 has the same layout as before. The table keeps no copy of the payload: a PUBLISH is resent only after
// a reconnect with Clean Session 0 (section 4.4), and the session store of a later part is the one that keeps the payloads.
//
// The inbound table holds the Packet Identifiers of the QoS 2 PUBLISH packets that the server sent and whose PUBREL has not come yet (section
// 4.3.3). While an identifier is held, a PUBLISH with it is a resend and is not dispatched again. The table exists only with the QoS 2 module.
//
// Both tables are sized by the builder (ClientBuilder.h). With a count of 0 (the default) the table is an empty class with no members, and the
// client holds it as a [[no_unique_address]] member, so a client without the module has no table and no handler. Each search returns the count
// itself when no entry is found, so the index of an entry is always below the count.
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


namespace Mqtt {


// What an outbound entry waits for. A QoS 1 entry waits for its PUBACK (section 3.4), and it is AwaitingAcknowledge. A QoS 2 entry waits for
// its PUBREC (section 3.5), which is AwaitingReceived. After the PUBREL that answers the PUBREC, it waits for its PUBCOMP (section 3.7): that is
// AwaitingComplete (MQTT 3.1.1 section 4.3.3). The enumeration is one byte, so an entry costs one byte of state.
enum class InFlightState : uint8 {
	AwaitingAcknowledge,
	AwaitingReceived,
	AwaitingComplete
};


// The state of each outbound entry, in an array of Count bytes. It is present only in a client built with QoS 2.
template <std::size_t Count, bool qualityTwoBuilt>
struct InFlightStates {
	std::array<InFlightState, Count> values{};


	InFlightState Get(std::size_t index) const {
		return values[index];
	}


	void Set(std::size_t index, InFlightState state) {
		values[index] = state;
	}
};


// The states of a client without QoS 2: an empty class, so the table has no state array.
template <std::size_t Count>
struct InFlightStates<Count, false> {
};


// The outbound table with Count entries, and the handler that each outcome goes to. The client calls the handler with ok for a PUBACK or a
// PUBCOMP, and with noConnection for each entry that a close frees.
template <typename DeliveryHandlerType, std::size_t Count, bool qualityTwoBuilt>
struct InFlightTable {
	DeliveryHandlerType deliveryHandler{};
	std::array<uint16, Count> identifiers{};
	[[no_unique_address]] InFlightStates<Count, qualityTwoBuilt> states{};


	// The index of the entry that holds identifier, or Count when no entry does. The identifier 0 is never in flight, so it finds nothing.
	std::size_t FindIdentifier(uint16 identifier) const {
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


	// The index of a free entry, or Count when every entry is in use.
	std::size_t FindFreeEntry() const {
		for (std::size_t index = 0U; index < Count; index++) {
			if (identifiers[index] == 0U) {
				return index;
			}
		}

		return Count;
	}


	// Frees the entry at index. Its state is not cleared: the next use of the entry sets it.
	void Free(std::size_t index) {
		identifiers[index] = 0U;
	}


	// True when no entry is in use.
	bool IsEmpty() const {
		for (uint16 identifier : identifiers) {
			if (identifier != 0U) {
				return false;
			}
		}

		return true;
	}
};


// The outbound table of a client without QoS 1 or QoS 2. It has no members, so the client that holds it has the size of a client without the module.
template <typename DeliveryHandlerType, bool qualityTwoBuilt>
struct InFlightTable<DeliveryHandlerType, 0U, qualityTwoBuilt> {
};


// The inbound table of QoS 2: the Packet Identifiers of the PUBLISH packets that were answered with PUBREC and whose PUBREL has not come. An entry
// is in use while its identifier is not 0. The table is cleared at every close of the connection (see Client::CloseConnection).
template <std::size_t Count>
struct InboundTable {
	std::array<uint16, Count> identifiers{};


	// The index of the entry that holds identifier, or Count when no entry does.
	std::size_t FindIdentifier(uint16 identifier) const {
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


	// The index of a free entry, or Count when every entry is in use. A full table refuses a new QoS 2 PUBLISH.
	std::size_t FindFreeEntry() const {
		for (std::size_t index = 0U; index < Count; index++) {
			if (identifiers[index] == 0U) {
				return index;
			}
		}

		return Count;
	}


	// Frees the entry at index, when the PUBREL that releases it arrives.
	void Free(std::size_t index) {
		identifiers[index] = 0U;
	}


	void Clear() {
		identifiers.fill(0U);
	}
};


// The inbound table of a client without QoS 2: an empty class.
template <>
struct InboundTable<0U> {
};


}
