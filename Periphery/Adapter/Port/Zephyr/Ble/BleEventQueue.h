#pragma once
#include <Adapter/BleAdapter.h>
#include <array>


// The events and subscription changes that wait for the application, in the order in which they happened. It is a ring of a fixed size with
// rules about what may be merged and what may be lost. It takes no lock and calls nobody: the caller holds a critical section around each
// call, takes an entry out with Pop(), leaves the section, and only then runs the callback of the entry.
//
// An entry names its connection by the index and by the generation, which is another one for each connection that uses the index.
//
// What bounds the queue. A connection has at most one Connected, one Disconnected, one MtuChanged, one SecurityChanged and one PairingFailed in
// it, and one change for each characteristic: a second one of the last kinds is merged with the first. Each connection index has its own
// share of the queue, which has room for the connection that ends and the one that begins on it. More than two connections of one index
// can wait only while a callback blocks for so long that a peer connects and leaves again and again. Then a connection whose Connected
// and Disconnected are both still queued leaves the queue whole: the application has never heard of it. The connection that lasts keeps all
// of its events. The shares are apart, so one peer cannot push out an event of another one.
template<uint8 Connections, uint16 Characteristics>
class BleEventQueue {
public:
	struct Entry {
		BleAdapter::Event event = BleAdapter::Event::Connected;
		BleAdapter::ConnectionHandle connection = BleAdapter::invalidConnection;
		uint16 generation = 0;

		// A connection that this device asked for as the central. The application waits for its events, so they are never lost.
		bool central = false;

		// Set for a subscription change, which has no event.
		BleAdapter::Characteristic *characteristic = nullptr;
		bool notify = false;
		bool indicate = false;


		bool IsSubscription() const {
			return characteristic != nullptr;
		}


		bool BelongsTo(BleAdapter::ConnectionHandle handle, uint16 connectionGeneration) const {
			return connection == handle && generation == connectionGeneration;
		}
	};


	// The share of one connection index: two connections with five events each, and one change for each characteristic.
	static constexpr uint32 indexShare = 10U + Characteristics;

	// The events that belong to no connection: the end of the advertising, of the scan and of a connect attempt that failed or was cancelled.
	// One of each can wait.
	static constexpr uint32 radioShare = 4U;
	static_assert(Connections * indexShare + radioShare <= 0x7FFFU, "VHAL BLE: the event queue is too large: lower CONFIG_BT_MAX_CONN or CONFIG_VHAL_BLE_CHARACTERISTICS");
	static constexpr uint16 capacity = static_cast<uint16>(Connections * indexShare + radioShare);


private:
	std::array<Entry, capacity> entries{};
	uint16 head = 0;
	uint16 count = 0;


public:
	bool IsEmpty() const {
		return count == 0;
	}


	uint16 GetCount() const {
		return count;
	}


	void Clear() {
		head = 0;
		count = 0;
	}


	// Appends the entry, or merges it with one that waits. False when it was lost: the share of its connection index is used up, and the rules
	// find nothing in it that may give way.
	bool Push(const Entry& entry) {
		if (Merge(entry)) {
			return true;
		}

		if (!entry.IsSubscription() && entry.event == BleAdapter::Event::Disconnected) {
			RemoveSubscriptions(entry.connection, entry.generation);
		}

		uint32 share = entry.connection == BleAdapter::invalidConnection ? radioShare : indexShare;
		if (CountOf(entry.connection) >= share && !MakeRoom(entry)) {
			return false;
		}

		At(count) = entry;
		count++;
		return true;
	}


	// Takes the oldest entry out. False when the queue is empty.
	bool Pop(Entry& entry) {
		if (count == 0) {
			return false;
		}

		entry = At(0);
		head = static_cast<uint16>((head + 1U) % capacity);
		count--;
		return true;
	}


private:
	Entry& At(uint16 position) {
		return entries[static_cast<std::size_t>((head + position) % capacity)];
	}


	uint32 CountOf(BleAdapter::ConnectionHandle connection) {
		uint32 result = 0U;
		for (uint16 position = 0; position < count; position++) {
			if (At(position).connection == connection) {
				result++;
			}
		}

		return result;
	}


	// Connected and Disconnected are never merged and never dropped alone: the application counts on the pair.
	static bool IsEssential(const Entry& entry) {
		return !entry.IsSubscription() && (entry.event == BleAdapter::Event::Connected || entry.event == BleAdapter::Event::Disconnected);
	}


	// A subscription change takes the place of an older one of the same characteristic, with the new flags. An event that is already waiting
	// for the same connection is not added again.
	bool Merge(const Entry& entry) {
		if (IsEssential(entry)) {
			return false;
		}

		for (uint16 position = 0; position < count; position++) {
			Entry& waiting = At(position);
			if (!waiting.BelongsTo(entry.connection, entry.generation) || waiting.characteristic != entry.characteristic) {
				continue;
			}

			if (entry.IsSubscription()) {
				waiting.notify = entry.notify;
				waiting.indicate = entry.indicate;
				return true;
			}

			if (waiting.event == entry.event) {
				return true;
			}
		}

		return false;
	}


	// Frees room in the share of the connection index of the new entry. A connection that the application has never heard of goes first. Without
	// one, the share is full of connections that this device asked for, and the oldest entry that may be lost goes.
	bool MakeRoom(const Entry& entry) {
		if (RemoveUnseenConnection(entry.connection)) {
			return true;
		}

		for (uint16 position = 0; position < count; position++) {
			if (At(position).connection == entry.connection && !IsEssential(At(position))) {
				Remove(position);
				return true;
			}
		}

		return false;
	}


	// A connection that has ended has no subscription to report, so its changes that still wait are taken out.
	void RemoveSubscriptions(BleAdapter::ConnectionHandle connection, uint16 generation) {
		uint16 position = 0;
		while (position < count) {
			if (At(position).IsSubscription() && At(position).BelongsTo(connection, generation)) {
				Remove(position);
			} else {
				position++;
			}
		}
	}


	// Removes the oldest connection of the index whose Connected and Disconnected both wait.
	bool RemoveUnseenConnection(BleAdapter::ConnectionHandle connection) {
		for (uint16 first = 0; first < count; first++) {
			const Entry begin = At(first);
			if (begin.connection != connection || begin.IsSubscription() || begin.event != BleAdapter::Event::Connected || begin.central) {
				continue;
			}

			for (uint16 last = static_cast<uint16>(first + 1U); last < count; last++) {
				const Entry& end = At(last);
				if (!end.IsSubscription() && end.event == BleAdapter::Event::Disconnected && end.BelongsTo(connection, begin.generation)) {
					RemoveConnection(connection, begin.generation);
					return true;
				}
			}
		}

		return false;
	}


	void RemoveConnection(BleAdapter::ConnectionHandle connection, uint16 generation) {
		uint16 position = 0;
		while (position < count) {
			if (At(position).BelongsTo(connection, generation)) {
				Remove(position);
			} else {
				position++;
			}
		}
	}


	// Takes one entry out and closes the gap behind it.
	void Remove(uint16 position) {
		for (uint16 next = position; next + 1U < count; next++) {
			At(next) = At(static_cast<uint16>(next + 1U));
		}

		count--;
	}
};
