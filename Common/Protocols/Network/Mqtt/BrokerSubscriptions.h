#pragma once
// The subscriptions of the MQTT broker (MQTT 3.1.1 sections 3.8 and 3.10). One pool holds the subscriptions of every client: an entry is the
// index of the slot that owns it and a copy of its Topic Filter. The pool has Count entries, and each filter is at most MaxFilterLength
// bytes, so the pool is fixed at compile time and nothing is allocated. The broker builds it with Subscriptions() in BrokerBuilder.h.
//
// With a count of 0 the pool is an empty class with no members, and the broker holds it as a [[no_unique_address]] member, so a broker
// without subscriptions carries no pool and no RAM for one. Its methods find nothing, so every SUBSCRIBE is refused and no message matches.
//
// The pool has no notion of a client, only of a slot: the broker frees a slot's entries when the slot closes (RemoveSlot), and a client
// that connects later starts with none. This is the rule of a Clean Session 0 connection too, until the session store module keeps them.
#include <Protocols/Network/Mqtt/Topic.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>


namespace Mqtt {


// One subscription: the index of the slot that owns it, its Topic Filter in filter (filterLength bytes), and whether the entry is in use.
// A free entry is not active.
template <std::size_t MaxFilterLength>
struct BrokerSubscriptionEntry {
	std::size_t slotIndex = 0U;
	std::array<char, MaxFilterLength> filter{};
	std::size_t filterLength = 0U;
	bool active = false;


	std::string_view Filter() const {
		return std::string_view(filter.data(), filterLength);
	}
};


template <std::size_t Count, std::size_t MaxFilterLength>
class BrokerSubscriptionPool {
public:
	using Entry = BrokerSubscriptionEntry<MaxFilterLength>;


private:
	std::array<Entry, Count> entries{};


public:
	// The active entry of the slot whose filter is equal to filter, character by character (MQTT 3.10.4), or nullptr when there is none.
	Entry* FindEntry(std::size_t slotIndex, std::string_view filter) {
		for (Entry& entry : entries) {
			if (entry.active && entry.slotIndex == slotIndex && entry.Filter() == filter) {
				return &entry;
			}
		}

		return nullptr;
	}


	// An entry that is not active, or nullptr when every entry is in use.
	Entry* FindFreeEntry() {
		for (Entry& entry : entries) {
			if (!entry.active) {
				return &entry;
			}
		}

		return nullptr;
	}


	// Makes the entry a subscription of the slot. The caller checks that the filter fits in MaxFilterLength.
	void Store(Entry& entry, std::size_t slotIndex, std::string_view filter) {
		std::copy(filter.begin(), filter.end(), entry.filter.begin());
		entry.filterLength = filter.size();
		entry.slotIndex = slotIndex;
		entry.active = true;
	}


	// Frees the entry of the slot whose filter is equal to filter, if there is one.
	void RemoveFilter(std::size_t slotIndex, std::string_view filter) {
		Entry* entry = FindEntry(slotIndex, filter);
		if (entry != nullptr) {
			entry->active = false;
		}
	}


	// Frees every entry of the slot. The broker calls it when the slot closes.
	void RemoveSlot(std::size_t slotIndex) {
		for (Entry& entry : entries) {
			if (entry.active && entry.slotIndex == slotIndex) {
				entry.active = false;
			}
		}
	}


	// True when one of the slot's entries has a filter that matches the Topic Name (MQTT 3.3.5: the message is sent to the slot once).
	bool Matches(std::size_t slotIndex, std::string_view topic) const {
		for (const Entry& entry : entries) {
			if (entry.active && entry.slotIndex == slotIndex && Topic::Matches(entry.Filter(), topic)) {
				return true;
			}
		}

		return false;
	}
};


// The pool of a broker with no subscriptions. It has no members, and its methods find nothing.
template <std::size_t MaxFilterLength>
class BrokerSubscriptionPool<0U, MaxFilterLength> {
public:
	using Entry = BrokerSubscriptionEntry<MaxFilterLength>;


public:
	Entry* FindEntry(std::size_t, std::string_view) {
		return nullptr;
	}


	Entry* FindFreeEntry() {
		return nullptr;
	}


	void Store(Entry&, std::size_t, std::string_view) {
	}


	void RemoveFilter(std::size_t, std::string_view) {
	}


	void RemoveSlot(std::size_t) {
	}


	bool Matches(std::size_t, std::string_view) const {
		return false;
	}
};


}
