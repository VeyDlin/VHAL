#pragma once
#include <Utilities/Buffer/RingIndexes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Memory/Storage.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>

// winbase.h defines a Win16 GetFreeSpace macro, which would take the name of the GetFreeSpace member of TimedRing in any program that includes it first.
#pragma push_macro("GetFreeSpace")
#undef GetFreeSpace

namespace VUB {


// Storage that exists only when the stack has a use for it. A disabled storage has no members, so a member of that type declared
// [[no_unique_address]] takes no RAM. Tag gives each stand-in its own type, so two disabled ones may share an address. The bytes of a
// buffer are not set when the stack is built: they are written ahead of each read, and the indexes say which of them are.
//
// The rings and the queues of the stack are the shared RingBuffer and PacketQueue (Utilities/Buffer), in the access mode of their
// contexts. The timed ring below is the one shape the shared classes do not hold: a byte with the time it was received, in two arrays
// that one shared index core (RingCursor) keeps in step.


// A byte buffer of Bytes bytes, or nothing.
template<bool Enabled, std::size_t Bytes, std::size_t Tag, typename Policy = Memory::Inside>
struct Buffer {
	typename Policy::template Storage<uint8, Bytes> bytes{};


	bool Ready() const {
		return bytes.Ready();
	}


	std::span<uint8> Span() {
		if (!Ready()) {
			return std::span<uint8>();
		}

		return std::span<uint8>(bytes.Data(), Bytes);
	}


	std::span<const uint8> Span() const {
		if (!Ready()) {
			return std::span<const uint8>();
		}

		return std::span<const uint8>(bytes.Data(), Bytes);
	}
};


template<std::size_t Bytes, std::size_t Tag, typename Policy>
struct Buffer<false, Bytes, Tag, Policy> {
	constexpr bool Ready() const {
		return true;
	}


	std::span<uint8> Span() {
		return std::span<uint8>();
	}


	std::span<const uint8> Span() const {
		return std::span<const uint8>();
	}
};


// A value of type T, or nothing.
template<bool Enabled, typename T, std::size_t Tag>
struct State {
	T value{};


	constexpr T& Get() {
		return value;
	}


	constexpr const T& Get() const {
		return value;
	}
};


template<typename T, std::size_t Tag>
struct State<false, T, Tag> {
};


// The stand-in of a storage that the stack does not enable. It has no members and is ready, so the stack checks the readiness of every
// storage the same way.
template<std::size_t Tag>
struct Disabled {
	constexpr bool Ready() const {
		return true;
	}
};


// A byte ring whose bytes carry the time they were received. Capacity bytes are held, in a storage of Capacity + 1 bytes and as many
// stamps. The producer (the receive interrupt) writes the byte and its stamp and then the head; the consumer (the main context) reads
// both and then the tail. The indexes are the shared RingCursor in its singleWriter form, so the two arrays need no critical section.
template<uint16 Capacity, typename Policy = Memory::Inside>
class TimedRing {
	static_assert(Capacity > 0, "TimedRing with a capacity of 0 is forbidden");
	static_assert(Capacity < 65535, "TimedRing keeps Capacity + 1 slots: Capacity must be below 65535");


public:
	bool Ready() const {
		return bytes.Ready() && stamps.Ready();
	}


	// Producer: the byte and the time it was received. filled when the ring holds Capacity bytes.
	ResultStatus Push(uint8 value, uint32 stamp) {
		if (!Ready()) {
			return ResultStatus::notReady;
		}

		uint16 writeSlot = 0;
		if (cursor.Room(Capacity, writeSlot) == 0) {
			return ResultStatus::filled;
		}

		bytes.Data()[writeSlot] = value;
		stamps.Data()[writeSlot] = stamp;
		cursor.Produce(Capacity, writeSlot, 1);
		return ResultStatus::ok;
	}


	// Consumer: the oldest byte and its time. empty when the ring holds no byte.
	ResultStatus Pop(uint8& value, uint32& stamp) {
		uint16 readSlot = 0;
		if (cursor.Available(Capacity, readSlot) == 0) {
			return ResultStatus::empty;
		}

		value = bytes.Data()[readSlot];
		stamp = stamps.Data()[readSlot];
		cursor.Consume(Capacity, readSlot, 1);
		return ResultStatus::ok;
	}


	// Producer: the byte and its time, or false when the ring is full or not ready. The inline per-byte form of Push.
	_AInline bool TryPush(uint8 value, uint32 stamp) {
		if (!Ready()) {
			return false;
		}

		uint16 writeSlot = 0;
		if (cursor.Room(Capacity, writeSlot) == 0) {
			return false;
		}

		bytes.Data()[writeSlot] = value;
		stamps.Data()[writeSlot] = stamp;
		cursor.Produce(Capacity, writeSlot, 1);
		return true;
	}


	// Consumer: the oldest byte and its time, or false when there is none. The inline per-byte form of Pop.
	bool TryPop(uint8& value, uint32& stamp) {
		uint16 readSlot = 0;
		if (cursor.Available(Capacity, readSlot) == 0) {
			return false;
		}

		value = bytes.Data()[readSlot];
		stamp = stamps.Data()[readSlot];
		cursor.Consume(Capacity, readSlot, 1);
		return true;
	}


	// Consumer: removes up to count of the oldest bytes and returns how many were removed.
	uint16 Drop(uint16 count) {
		return cursor.Drop(Capacity, count);
	}


	// The bytes held. A snapshot of both indexes.
	uint16 Size() const {
		return cursor.Size(Capacity);
	}


	uint16 GetFreeSpace() const {
		return static_cast<uint16>(Capacity - Size());
	}


private:
	typename Policy::template Storage<uint8, Capacity + 1> bytes{};
	typename Policy::template Storage<uint32, Capacity + 1> stamps{};
	RingCursor<true> cursor;
};

}

#pragma pop_macro("GetFreeSpace")
