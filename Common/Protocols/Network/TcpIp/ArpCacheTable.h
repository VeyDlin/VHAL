#pragma once
// The ARP cache of the interface: a fixed table of IPv4 address to MAC address pairs, learned from ARP packets (RFC 826). The table
// has entryCount entries and never allocates.
//
// The policy, which the wiki page gives in full:
// - An entry lives 300 seconds from its last use. A use is an ARP packet that updates or adds the entry, and a send that looks it up.
//   An entry not used for 300 seconds is gone: a lookup misses it, and it is replaced before any entry that is still live.
// - When the table is full, the entry with the oldest last use is replaced (least recently used). An expired entry is always among the
//   oldest, so it is replaced first.
// - An entry of the same address is reused, so an address never has two entries.
//
// Merge is the rule of RFC 826: an ARP packet whose sender pair is already in the table updates that entry, whoever the packet is for.
// A pair that is not in the table is added only when the packet is for this interface, which the caller decides. Times are the
// interface's clock in milliseconds. The differences are taken as unsigned counts, so the policy holds across a wrap of the clock.
#include <Adapter/Utilities/NetworkTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Time/Ticks.h>
#include <array>
#include <cstddef>


namespace TcpIp {


template <std::size_t entryCount>
class ArpCacheTable {
public:
	// The lifetime of an entry from its last use, in milliseconds (300 seconds).
	static constexpr uint32 lifetimeMs = 300000U;


	struct Entry {
		Ipv4Address address;
		MacAddress macAddress;
		uint32 lastUseMs = 0U;
		bool used = false;
	};


private:
	std::array<Entry, entryCount> entries{};


public:
	// The MAC address of the live entry for address, if there is one. A hit is a use: the entry lives another lifetimeMs from nowMs.
	bool Lookup(Ipv4Address address, uint32 nowMs, MacAddress& macAddress) {
		Entry* entry = FindLive(address, nowMs);
		if (entry == nullptr) {
			return false;
		}

		entry->lastUseMs = nowMs;
		macAddress = entry->macAddress;
		return true;
	}


	// True when a live entry holds address at nowMs. Unlike Lookup, it does not count as a use, so a check that sends nothing leaves the lifetime of
	// the entry as it is.
	bool Contains(Ipv4Address address, uint32 nowMs) const {
		for (const Entry& entry : entries) {
			if (entry.used && entry.address == address && !Ticks::Elapsed(nowMs, entry.lastUseMs, lifetimeMs)) {
				return true;
			}
		}

		return false;
	}


	// Updates the live entry for address with macAddress, and counts it as a use (the merge of RFC 826). Returns false when there is no live
	// entry, and then the table is not changed.
	bool Merge(Ipv4Address address, const MacAddress& macAddress, uint32 nowMs) {
		Entry* entry = FindLive(address, nowMs);
		if (entry == nullptr) {
			return false;
		}

		entry->macAddress = macAddress;
		entry->lastUseMs = nowMs;
		return true;
	}


	// Adds the pair as a live entry, replacing the entry of the same address, else a free entry, else the least recently used one.
	void Insert(Ipv4Address address, const MacAddress& macAddress, uint32 nowMs) {
		Entry* target = FindAny(address);
		if (target == nullptr) {
			target = FindFree();
		}

		if (target == nullptr) {
			target = FindLeastRecentlyUsed(nowMs);
		}

		target->address = address;
		target->macAddress = macAddress;
		target->lastUseMs = nowMs;
		target->used = true;
	}


	// Removes every entry.
	void Clear() {
		for (Entry& entry : entries) {
			entry.used = false;
		}
	}


private:
	// The entry of address that is still live.
	Entry* FindLive(Ipv4Address address, uint32 nowMs) {
		for (Entry& entry : entries) {
			if (entry.used && entry.address == address && !Ticks::Elapsed(nowMs, entry.lastUseMs, lifetimeMs)) {
				return &entry;
			}
		}

		return nullptr;
	}


	// The entry of address, live or expired. Insert reuses it, so an address never has two entries.
	Entry* FindAny(Ipv4Address address) {
		for (Entry& entry : entries) {
			if (entry.used && entry.address == address) {
				return &entry;
			}
		}

		return nullptr;
	}


	Entry* FindFree() {
		for (Entry& entry : entries) {
			if (!entry.used) {
				return &entry;
			}
		}

		return nullptr;
	}


	// The used entry with the largest age. Ages are wrap-safe differences, so the choice is right across a wrap of the clock.
	Entry* FindLeastRecentlyUsed(uint32 nowMs) {
		Entry* oldest = &entries[0];
		uint32 oldestAge = nowMs - oldest->lastUseMs;
		for (Entry& entry : entries) {
			uint32 age = nowMs - entry.lastUseMs;
			if (age > oldestAge) {
				oldest = &entry;
				oldestAge = age;
			}
		}

		return oldest;
	}
};


}
