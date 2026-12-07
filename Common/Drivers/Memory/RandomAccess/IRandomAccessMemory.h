#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// A byte range of a memory: start is included and end is excluded. A range is a caller's window into a memory; the memory
// contract itself covers the whole capacity.
struct MemoryRange {
	uint32 start = 0;
	uint32 end = 0;
};


// A byte-addressable memory that can be read: a PSRAM, a raw flash part, a RAM window. The read half of a memory, shared by the
// random-access memory and the raw flash contract. A part with erase units adds its own write and erase rules; this contract only
// promises a read of a byte range.
//
// Context: Read is thread context only and may block for a bounded time. GetCapacity is constant and callable from any context.
// Initialisation: before a successful initialisation GetCapacity returns 0 and Read returns noInit.
// Range: address and data.size() must lie inside the capacity; outOfRange when they do not. An empty read at the capacity is ok.
// Address width: an address and a capacity are 32-bit. Every byte-addressable part this tree drives is below 4 GiB, and the
// narrower type keeps the range check and the drivers' address math free of 64-bit division.
class IReadableMemory {
public:
	virtual uint32 GetCapacity() const = 0;


	virtual ResultStatus Read(uint32 address, std::span<uint8> data) = 0;


protected:
	// Not deleted through the base: the destructor is protected and non-virtual, so no deleting destructor (and no heap free) is linked
	// into a program that never deletes a memory through its base.
	~IReadableMemory() = default;


	// The range check shared by the implementations. A start at the capacity with an empty range is ok; anything past the
	// capacity is outOfRange. The address compare is 32-bit; the size is a size_t and is compared as one.
	static ResultStatus CheckRange(uint32 capacity, uint32 address, std::size_t size) {
		if (address > capacity || size > static_cast<std::size_t>(capacity - address)) {
			return ResultStatus::outOfRange;
		}

		return ResultStatus::ok;
	}
};


// A byte-addressable memory that can be read and written, with no erase and no busy: a serial PSRAM. A write replaces the bytes
// at the range; it never clears bits and never needs an erase first.
//
// Context: Read and Write are thread context only and may block for a bounded time. GetCapacity is constant and callable from any
// context.
// Initialisation: before a successful initialisation GetCapacity returns 0 and Read and Write return noInit.
// Range: the rule of IReadableMemory; a write of an empty range at the capacity is ok.
class IRandomAccessMemory : public IReadableMemory {
public:
	virtual ResultStatus Write(uint32 address, std::span<const uint8> data) = 0;


protected:
	// Declared here, not implicit: an implicit destructor would be public and non-virtual on a polymorphic class.
	~IRandomAccessMemory() = default;
};
