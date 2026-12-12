#pragma once
// The in-flight table of the MQTT client's QoS 1 module (MQTT 3.1.1 sections 2.3.1 and 4.3.2). It holds the Packet Identifier of each PUBLISH
// at QoS 1 that is waiting for its PUBACK, and the delivery handler that reports the outcome of each one. An entry is in use while its
// identifier is not 0, because 0 is not a Packet Identifier (section 2.3.1). The table keeps no copy of the payload: a PUBLISH is resent
// only after a reconnect with Clean Session 0 (section 4.4), and the session store of a later part is the one that keeps the payloads.
//
// The client builds the table with the QualityOfService setting of ClientBuilder.h. With a count of 0 (the default) the table is an empty
// class with no members, and the client holds it as a [[no_unique_address]] member, so a client without QoS 1 has no table and no handler.
#include <Utilities/DataTypes.h>
#include <array>
#include <cstddef>


namespace Mqtt {


// The table with Count entries, and the handler that each outcome goes to. The client calls the handler with ok for a PUBACK, and with
// noConnection for each entry that a close frees.
template <typename DeliveryHandlerType, std::size_t Count>
struct InFlightTable {
	DeliveryHandlerType deliveryHandler{};
	std::array<uint16, Count> identifiers{};


	// The entry that holds identifier, or nullptr when no entry does. The identifier 0 is never in flight, so it finds nothing.
	uint16* FindIdentifier(uint16 identifier) {
		if (identifier == 0U) {
			return nullptr;
		}

		for (uint16& entry : identifiers) {
			if (entry == identifier) {
				return &entry;
			}
		}

		return nullptr;
	}


	// A free entry, or nullptr when every entry is in use.
	uint16* FindFreeEntry() {
		for (uint16& entry : identifiers) {
			if (entry == 0U) {
				return &entry;
			}
		}

		return nullptr;
	}


	// True when no entry is in use.
	bool IsEmpty() const {
		for (uint16 entry : identifiers) {
			if (entry != 0U) {
				return false;
			}
		}

		return true;
	}
};


// The table of a client without QoS 1. It has no members, so the client that holds it has the size of a client without the module.
template <typename DeliveryHandlerType>
struct InFlightTable<DeliveryHandlerType, 0U> {
};


}
