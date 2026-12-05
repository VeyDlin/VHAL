#pragma once
#include <VHAL.h>
#include <Utilities/DataTypes.h>
#include <atomic>
#include <bit>
#include <cstddef>
#include <type_traits>

// How a ring or a packet queue is accessed:
//   locked        any number of writers; every access takes a critical section
//   singleWriter  one producer context writes, one consumer context reads; no critical section. The indexes are published with
//                 stores and read with loads that order the data of an element ahead of its index: release and acquire on a
//                 multi-core port, and a compiler fence alone when the port defines VHAL_SINGLE_CORE (one core, no barrier).
//   callerLocked  the caller serializes every access; no critical section and no barrier
//   singleWriterOverwrite
//                 one producer context writes, one consumer context reads; no critical section. The producer overwrites the oldest
//                 element when the ring is full, and the consumer reads the newest window by index instead of popping. The mode keeps
//                 a 32-bit count and a power-of-two mask, so its capacity may pass 65535. RingBuffer offers this mode; a PacketQueue
//                 does not.
enum class RingAccess : uint8 {
	locked,
	singleWriter,
	callerLocked,
	singleWriterOverwrite
};


// Whether a ring keeps transactional marks: MarkRead, CommitReads, RollbackReads and GetUncommittedCount. A ring with no marks has no
// mark count and no check of one, so its code and its RAM carry nothing for them.
enum class RingMarks : uint8 {
	none,
	transactional
};


// Reads an index that the other context publishes. A single core needs only the compiler kept from moving the data reads above the
// read of the index; a multi-core port needs an acquire load.
_AInline uint16 LoadPublished(const std::atomic<uint16>& index) {
#if defined(VHAL_SINGLE_CORE)
	uint16 value = index.load(std::memory_order_relaxed);
	std::atomic_signal_fence(std::memory_order_acquire);
	return value;
#else
	return index.load(std::memory_order_acquire);
#endif
}


// Publishes an index after the data it covers. A single core needs only the compiler kept from moving the store above the data writes;
// a multi-core port needs a release store.
_AInline void StorePublished(std::atomic<uint16>& index, uint16 value) {
#if defined(VHAL_SINGLE_CORE)
	std::atomic_signal_fence(std::memory_order_release);
	index.store(value, std::memory_order_relaxed);
#else
	index.store(value, std::memory_order_release);
#endif
}


// The 32-bit forms for the singleWriterOverwrite count, which runs the whole uint32 range and wraps.
_AInline uint32 LoadPublished(const std::atomic<uint32>& index) {
#if defined(VHAL_SINGLE_CORE)
	uint32 value = index.load(std::memory_order_relaxed);
	std::atomic_signal_fence(std::memory_order_acquire);
	return value;
#else
	return index.load(std::memory_order_acquire);
#endif
}


_AInline void StorePublished(std::atomic<uint32>& index, uint32 value) {
#if defined(VHAL_SINGLE_CORE)
	std::atomic_signal_fence(std::memory_order_release);
	index.store(value, std::memory_order_relaxed);
#else
	index.store(value, std::memory_order_release);
#endif
}


// The head and the tail of a singleWriter ring. The producer writes head and the consumer writes tail, and each reads the other with
// LoadPublished. The entries are the slots from the tail up to the head, and one slot stays empty.
class RingIndexes {
public:
	std::atomic<uint16> head;
	std::atomic<uint16> tail;


	constexpr RingIndexes()
		: head(0)
		, tail(0) {
	}


	RingIndexes(const RingIndexes& other)
		: head(other.head.load(std::memory_order_relaxed))
		, tail(other.tail.load(std::memory_order_relaxed)) {
	}


	RingIndexes& operator=(const RingIndexes& other) {
		head.store(other.head.load(std::memory_order_relaxed), std::memory_order_relaxed);
		tail.store(other.tail.load(std::memory_order_relaxed), std::memory_order_relaxed);
		return *this;
	}


	void Reset() {
		head.store(0, std::memory_order_relaxed);
		tail.store(0, std::memory_order_relaxed);
	}
};


// The count of a singleWriterOverwrite ring: the number of pushes since the ring was constructed. The slot of a push is the count
// masked by capacity - 1, and the count runs over the whole uint32 range and wraps. A power-of-two capacity divides 2^32, so the slot
// after the wrap continues the ring. The count is also the place of the oldest element: the slot of the next push. The writer owns the
// count and the reader loads it with LoadPublished.
class OverwriteIndexes {
public:
	std::atomic<uint32> count;


	constexpr OverwriteIndexes()
		: count(0) {
	}


	OverwriteIndexes(const OverwriteIndexes& other)
		: count(other.count.load(std::memory_order_relaxed)) {
	}


	OverwriteIndexes& operator=(const OverwriteIndexes& other) {
		count.store(other.count.load(std::memory_order_relaxed), std::memory_order_relaxed);
		return *this;
	}


	void Reset() {
		count.store(0, std::memory_order_relaxed);
	}


	// The slots that hold a window of capacity elements: exactly the capacity.
	static constexpr uint32 SlotCount(uint32 capacity) {
		return capacity;
	}


	// The slot written by the push at this count, in a ring of mask + 1 slots. The mask is capacity - 1.
	static uint32 WriteSlot(uint32 written, uint32 mask) {
		return written & mask;
	}


	// The count after one push. It wraps at 2^32; the mask divides 2^32, so the slot after the wrap continues the ring.
	static uint32 Next(uint32 written) {
		return written + 1;
	}


	// The slot of the element places before the newest one at this published count, in a ring of mask + 1 slots.
	static uint32 NewestSlot(uint32 published, uint32 places, uint32 mask) {
		return (published - 1 - places) & mask;
	}
};


// The indexes of a locked or callerLocked ring: the slot of the oldest element and the number of elements. A critical section, or the
// caller, guards both.
struct LockedCursor {
	uint16 readIndex = 0;
	uint16 size = 0;


	constexpr void Reset() {
		readIndex = 0;
		size = 0;
	}
};


// The indexes of a ring or a packet queue of a capacity. Concurrent is true for singleWriter, which keeps RingIndexes and one slot more
// than its capacity; the other modes keep LockedCursor and exactly the capacity in slots. Marks is true for a ring whose transactional
// reads are marked (RingBuffer): only such a cursor keeps the count of marked reads. The capacity is an argument of each call, so a class
// of this template holds no element type.
template <bool Concurrent, bool Marks = false>
class RingCursor {
private:
	using Indexes = std::conditional_t<Concurrent, RingIndexes, LockedCursor>;

	// A cursor without marks has no such count: its member is empty, and takes no RAM.
	struct NoMarks {
	};


	using MarkCount = std::conditional_t<Marks, uint16, NoMarks>;

	Indexes indexes;
	[[no_unique_address]] MarkCount uncommittedReadCount{};


public:
	// The slots that hold a capacity of elements.
	static constexpr uint16 SlotCount(uint16 capacity) {
		return Concurrent ? static_cast<uint16>(capacity + 1) : capacity;
	}


	// The slot places after index, in a ring of slots slots. index is below slots and places is at most slots, so one subtraction wraps the
	// sum. No division is used: a core without a divide instruction would link the library's division routine for it.
	static uint16 Advance(uint16 index, uint32 places, uint16 slots) {
		uint32 slot = static_cast<uint32>(index) + places;
		if (slot >= slots) {
			slot -= slots;
		}

		return static_cast<uint16>(slot);
	}


	// The slot places after index, in a ring of Slots slots, with the size known at compile time. The slot is the one Advance gives;
	// a power-of-two ring wraps with one AND, and any other size keeps the compare-and-subtract.
	template <uint16 Slots>
	static uint16 AdvanceIn(uint16 index, uint32 places) {
		if constexpr (std::has_single_bit(Slots)) {
			return static_cast<uint16>((static_cast<uint32>(index) + places) & (static_cast<uint32>(Slots) - 1));
		} else {
			return Advance(index, places, Slots);
		}
	}


	// The slot after index, in a ring of Slots slots, for the single-element paths: the last slot wraps to 0. The compare comes before the
	// add, so the add never passes the last slot.
	template <uint16 Slots>
	static uint16 Next(uint16 index) {
		return index == static_cast<uint16>(Slots - 1) ? 0 : static_cast<uint16>(index + 1);
	}


	// The count of elements held. A snapshot: both indexes are read.
	uint16 Size([[maybe_unused]] uint16 capacity) const {
		if constexpr (Concurrent) {
			return Held(LoadPublished(indexes.head), LoadPublished(indexes.tail), SlotCount(capacity));
		} else {
			return indexes.size;
		}
	}


	// Producer: the free elements, and the slot where the next element goes. Each index is read once: the producer's own head plainly,
	// the consumer's tail with LoadPublished, so the slot is free before the caller writes it.
	_AInline uint16 Room(uint16 capacity, uint16& writeSlot) const {
		if constexpr (Concurrent) {
			writeSlot = indexes.head.load(std::memory_order_relaxed);
			uint16 used = Held(writeSlot, LoadPublished(indexes.tail), SlotCount(capacity));
			return static_cast<uint16>(capacity - used);
		} else {
			uint16 used = indexes.size;
			writeSlot = Advance(indexes.readIndex, used, capacity);
			return static_cast<uint16>(capacity - used);
		}
	}


	// Consumer: the held elements, and the slot of the oldest one. Each index is read once: the consumer's own tail plainly, the
	// producer's head with LoadPublished, so the data behind the head is visible.
	_AInline uint16 Available([[maybe_unused]] uint16 capacity, uint16& readSlot) const {
		if constexpr (Concurrent) {
			readSlot = indexes.tail.load(std::memory_order_relaxed);
			return Held(LoadPublished(indexes.head), readSlot, SlotCount(capacity));
		} else {
			readSlot = indexes.readIndex;
			return indexes.size;
		}
	}


	// Consumer: whether no element is held, and the slot of the oldest one. The single-element reads use this form: it compares the two
	// indexes, where Available counts the held elements.
	_AInline bool Empty(uint16& readSlot) const {
		if constexpr (Concurrent) {
			readSlot = indexes.tail.load(std::memory_order_relaxed);
			return readSlot == LoadPublished(indexes.head);
		} else {
			readSlot = indexes.readIndex;
			return indexes.size == 0;
		}
	}


	// The slot of the oldest element.
	uint16 ReadSlot() const {
		if constexpr (Concurrent) {
			return indexes.tail.load(std::memory_order_relaxed);
		} else {
			return indexes.readIndex;
		}
	}


	// Producer: whether no element can be added, and the slot where the next one goes. The single-element writes use this form: a singleWriter
	// ring is full when the slot after the head is the tail, so no count is taken.
	template <uint16 Capacity>
	_AInline bool Full(uint16& writeSlot) const {
		if constexpr (Concurrent) {
			constexpr uint16 slots = SlotCount(Capacity);
			writeSlot = indexes.head.load(std::memory_order_relaxed);
			return Next<slots>(writeSlot) == LoadPublished(indexes.tail);
		} else {
			uint16 used = indexes.size;
			writeSlot = AdvanceIn<Capacity>(indexes.readIndex, used);
			return used == Capacity;
		}
	}


	// Publishes count elements written from writeSlot, which Room returned.
	_AInline void Produce(uint16 capacity, [[maybe_unused]] uint16 writeSlot, uint16 count) {
		if constexpr (Concurrent) {
			StorePublished(indexes.head, Advance(writeSlot, count, SlotCount(capacity)));
		} else {
			indexes.size = static_cast<uint16>(indexes.size + count);
		}
	}


	// Releases count elements from readSlot, which Available returned. The data of them must be read first.
	_AInline void Consume(uint16 capacity, uint16 readSlot, uint16 count) {
		if constexpr (Concurrent) {
			StorePublished(indexes.tail, Advance(readSlot, count, SlotCount(capacity)));
		} else {
			indexes.readIndex = Advance(readSlot, count, capacity);
			indexes.size = static_cast<uint16>(indexes.size - count);
		}
	}


	// Removes up to count of the oldest elements and returns how many. Nothing is removed while marked reads are uncommitted.
	uint16 Drop(uint16 capacity, uint16 count) {
		if constexpr (Marks) {
			if (uncommittedReadCount > 0) {
				return 0;
			}
		}

		uint16 readSlot = 0;
		uint16 available = Available(capacity, readSlot);
		uint16 dropped = count < available ? count : available;
		Consume(capacity, readSlot, dropped);

		return dropped;
	}


	// Marks count elements as read. The marks are not removed until CommitReads, and are refused when they exceed the held elements.
	bool MarkRead(uint16 capacity, uint16 count) requires Marks {
		if (count > Size(capacity) - uncommittedReadCount) {
			return false;
		}

		uncommittedReadCount = static_cast<uint16>(uncommittedReadCount + count);
		return true;
	}


	// Removes the marked elements.
	void CommitReads(uint16 capacity) requires Marks {
		Consume(capacity, ReadSlot(), uncommittedReadCount);
		uncommittedReadCount = 0;
	}


	// The forms below take the capacity as a template argument, so a power-of-two ring wraps with one AND, and the code of a call
	// holds no test of the capacity. RingBuffer uses them, as its capacity is a template argument. The run-time forms above stay for a
	// capacity that is a value, as the VUB storage uses them.
	template <uint16 Capacity>
	_AInline uint16 Room(uint16& writeSlot) const {
		if constexpr (Concurrent) {
			writeSlot = indexes.head.load(std::memory_order_relaxed);
			uint16 used = Held(writeSlot, LoadPublished(indexes.tail), SlotCount(Capacity));
			return static_cast<uint16>(Capacity - used);
		} else {
			uint16 used = indexes.size;
			writeSlot = AdvanceIn<Capacity>(indexes.readIndex, used);
			return static_cast<uint16>(Capacity - used);
		}
	}


	template <uint16 Capacity>
	_AInline void Produce([[maybe_unused]] uint16 writeSlot, uint16 count) {
		constexpr uint16 slots = SlotCount(Capacity);
		if constexpr (Concurrent) {
			StorePublished(indexes.head, AdvanceIn<slots>(writeSlot, count));
		} else {
			indexes.size = static_cast<uint16>(indexes.size + count);
		}
	}


	template <uint16 Capacity>
	_AInline void Consume(uint16 readSlot, uint16 count) {
		constexpr uint16 slots = SlotCount(Capacity);
		if constexpr (Concurrent) {
			StorePublished(indexes.tail, AdvanceIn<slots>(readSlot, count));
		} else {
			indexes.readIndex = AdvanceIn<slots>(readSlot, count);
			indexes.size = static_cast<uint16>(indexes.size - count);
		}
	}


	// Publishes one element written at writeSlot, which Full returned. The singleWriter form wraps with Next.
	template <uint16 Capacity>
	_AInline void ProduceOne(uint16 writeSlot) {
		if constexpr (Concurrent) {
			StorePublished(indexes.head, Next<SlotCount(Capacity)>(writeSlot));
		} else {
			Produce<Capacity>(writeSlot, 1);
		}
	}


	// Releases one element at readSlot, which Empty returned. The data of it must be read first.
	template <uint16 Capacity>
	_AInline void ConsumeOne(uint16 readSlot) {
		if constexpr (Concurrent) {
			StorePublished(indexes.tail, Next<SlotCount(Capacity)>(readSlot));
		} else {
			Consume<Capacity>(readSlot, 1);
		}
	}


	template <uint16 Capacity>
	uint16 Drop(uint16 count) {
		if constexpr (Marks) {
			if (uncommittedReadCount > 0) {
				return 0;
			}
		}

		uint16 readSlot = 0;
		uint16 available = Available(Capacity, readSlot);
		uint16 dropped = count < available ? count : available;
		Consume<Capacity>(readSlot, dropped);

		return dropped;
	}


	template <uint16 Capacity>
	void CommitReads() requires Marks {
		Consume<Capacity>(ReadSlot(), uncommittedReadCount);
		uncommittedReadCount = 0;
	}


	void RollbackReads() requires Marks {
		uncommittedReadCount = 0;
	}


	uint16 Uncommitted() const requires Marks {
		return uncommittedReadCount;
	}


	// Sets the count of a locked cursor. The producer owns the count of a singleWriter cursor, so it is not set there.
	void SetCount(uint16 count) {
		static_assert(!Concurrent, "RingCursor::SetCount writes the count, which the producer owns in singleWriter mode");
		indexes.size = count;
	}


	constexpr void Reset() {
		indexes.Reset();
		if constexpr (Marks) {
			uncommittedReadCount = 0;
		}
	}


private:
	// The entries from tail up to head, in a ring of slots slots. Both indexes are below slots, so one subtraction wraps the difference.
	static uint16 Held(uint16 head, uint16 tail, uint16 slots) {
		uint32 held = static_cast<uint32>(head) + slots - tail;
		if (held >= slots) {
			held -= slots;
		}

		return static_cast<uint16>(held);
	}
};
