#pragma once
// The subscriptions of the MQTT broker (MQTT 3.1.1 sections 3.8 and 3.10). One pool holds the subscriptions of every client: an entry is the
// index of the slot that owns it, a copy of its Topic Filter, and, when the QoS 1 module is on, the QoS granted for it. The pool has Count
// entries, and each filter is at most MaxFilterLength bytes, so the pool is fixed at compile time and nothing is allocated. The broker builds
// it with Subscriptions() in BrokerBuilder.h.
//
// With a count of 0 the pool is an empty class with no members, and the broker holds it as a [[no_unique_address]] member, so a broker
// without subscriptions carries no pool and no RAM for one. Its methods find nothing, so every SUBSCRIBE is refused and no message matches.
//
// The granted QoS is kept in each entry only when GrantsQualityOfService is true, which the broker sets when QualityOfService() chooses a
// QoS above 0. Without it the grant is QoS 0, so the entry has no field for it, and the pool is the same size as before the module.
//
// The pool has no notion of a client, only of a slot: the broker frees a slot's entries when the slot closes (RemoveSlot), and a client
// that connects later starts with none. A Clean Session 0 connection with a session store (BrokerSessionStore.h) has its entries restored from
// the store when it connects, and the store keeps them after the close, so the pool is then the routing source only while the client is connected.
//
// The per-client cap of Subscriptions() (BrokerBuilder.h) counts the entries of one slot with CountEntries, which walks the pool. The count is not
// kept in a field, so the cap takes no RAM and needs no bookkeeping in Store, RemoveFilter or RemoveSlot. It costs one comparison per entry, and it
// runs only for a new filter of a SUBSCRIBE and for each filter of a restore. Without the cap nothing calls it.
#include <Protocols/Network/Mqtt/Packet.h>
#include <Protocols/Network/Mqtt/Topic.h>
#include <Utilities/DataTypes.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>


namespace Mqtt {


// The QoS granted to an entry (MQTT 3.1.1 sections 3.8.4 and 3.9.3). It is a field only when the QoS 1 module is on. Without it the grant
// is an empty class, which takes no space in the entry.
template <bool Enabled>
struct BrokerSubscriptionGrant {
};


template <>
struct BrokerSubscriptionGrant<true> {
	QualityOfService granted = QualityOfService::AtMostOnce;
};


// One subscription: the index of the slot that owns it, its Topic Filter in filter (filterLength bytes), and whether the entry is in use.
// A free entry is not active. The grant is the QoS of the SUBACK for the filter, when GrantsQualityOfService is true.
template <std::size_t MaxFilterLength, bool GrantsQualityOfService>
struct BrokerSubscriptionEntry {
	std::size_t slotIndex = 0U;
	std::array<char, MaxFilterLength> filter{};
	std::size_t filterLength = 0U;
	bool active = false;

	[[no_unique_address]] BrokerSubscriptionGrant<GrantsQualityOfService> grant{};


	std::string_view Filter() const {
		return std::string_view(filter.data(), filterLength);
	}
};


template <std::size_t Count, std::size_t MaxFilterLength, bool GrantsQualityOfService = false>
class BrokerSubscriptionPool {
public:
	using Entry = BrokerSubscriptionEntry<MaxFilterLength, GrantsQualityOfService>;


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


	// The number of entries in use by the slot. The per-client cap of the broker compares it with the cap (see the comment of the file).
	std::size_t CountEntries(std::size_t slotIndex) const {
		std::size_t count = 0U;
		for (const Entry& entry : entries) {
			if (entry.active && entry.slotIndex == slotIndex) {
				count++;
			}
		}

		return count;
	}


	// Makes the entry a subscription of the slot, with the QoS granted for it. The caller checks that the filter fits in MaxFilterLength.
	// The granted QoS is kept only when the pool grants QoS, and it is QoS 0 otherwise.
	void Store(Entry& entry, std::size_t slotIndex, std::string_view filter, QualityOfService granted) {
		std::copy(filter.begin(), filter.end(), entry.filter.begin());
		entry.filterLength = filter.size();
		entry.slotIndex = slotIndex;
		entry.active = true;
		SetGranted(entry, granted);
	}


	// Replaces the QoS granted for a filter that the slot already holds (MQTT-3.8.4-3). Nothing is kept without the QoS module.
	void SetGranted(Entry& entry, QualityOfService granted) {
		if constexpr (GrantsQualityOfService) {
			entry.grant.granted = granted;
		}
	}


	// The QoS granted for an entry. It is QoS 0 without the QoS module, since then nothing is granted above it.
	QualityOfService GrantedQuality(const Entry& entry) const {
		if constexpr (GrantsQualityOfService) {
			return entry.grant.granted;
		} else {
			return QualityOfService::AtMostOnce;
		}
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


	// True when one of the slot's entries has a filter that matches the Topic Name (MQTT 3.3.5: the message is sent to the slot once). The
	// highestGranted is set to the highest QoS granted among those entries (MQTT-3.3.5-1), and it is QoS 0 when none matches or without the QoS module.
	bool Matches(std::size_t slotIndex, std::string_view topic, QualityOfService& highestGranted) const {
		bool matched = false;
		highestGranted = QualityOfService::AtMostOnce;
		for (const Entry& entry : entries) {
			if (entry.active && entry.slotIndex == slotIndex && Topic::Matches(entry.Filter(), topic)) {
				matched = true;
				if constexpr (GrantsQualityOfService) {
					if (entry.grant.granted > highestGranted) {
						highestGranted = entry.grant.granted;
					}
				}
			}
		}

		return matched;
	}
};


// The pool of a broker with no subscriptions. It has no members, and its methods find nothing.
template <std::size_t MaxFilterLength, bool GrantsQualityOfService>
class BrokerSubscriptionPool<0U, MaxFilterLength, GrantsQualityOfService> {
public:
	using Entry = BrokerSubscriptionEntry<MaxFilterLength, GrantsQualityOfService>;


public:
	Entry* FindEntry(std::size_t, std::string_view) {
		return nullptr;
	}


	Entry* FindFreeEntry() {
		return nullptr;
	}


	std::size_t CountEntries(std::size_t) const {
		return 0U;
	}


	void Store(Entry&, std::size_t, std::string_view, QualityOfService) {
	}


	void SetGranted(Entry&, QualityOfService) {
	}


	QualityOfService GrantedQuality(const Entry&) const {
		return QualityOfService::AtMostOnce;
	}


	void RemoveFilter(std::size_t, std::string_view) {
	}


	void RemoveSlot(std::size_t) {
	}


	bool Matches(std::size_t, std::string_view, QualityOfService& highestGranted) const {
		highestGranted = QualityOfService::AtMostOnce;
		return false;
	}
};


}
