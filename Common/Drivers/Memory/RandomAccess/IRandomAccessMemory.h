#pragma once
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <span>


// A byte range of a memory: start is included and end is excluded. A range is a caller's window into a memory; the memory
// contract itself covers the whole capacity.
struct MemoryRange {
	uint64 start = 0;
	uint64 end = 0;
};


// A byte-addressable memory that can be read: a PSRAM, a raw flash part, a RAM window. The read half of a memory, shared by the
// random-access memory and the raw flash contract. A part with erase units adds its own write and erase rules; this contract only
// promises a read of a byte range.
//
// Context: Read is thread context only and may block for a bounded time. GetCapacity is constant and callable from any context.
// Initialisation: before a successful initialisation GetCapacity returns 0 and Read returns noInit.
// Range: address and data.size() must lie inside the capacity; outOfRange when they do not. An empty read at the capacity is ok.
class IReadableMemory {
public:
	virtual ~IReadableMemory() = default;


	virtual uint64 GetCapacity() const = 0;


	virtual ResultStatus Read(uint64 address, std::span<uint8> data) = 0;


protected:
	// The range check shared by the implementations: a 64-bit compare once per call. A start at the capacity with an empty range
	// is ok; anything past the capacity is outOfRange.
	static ResultStatus CheckRange(uint64 capacity, uint64 address, std::size_t size) {
		uint64 length = static_cast<uint64>(size);

		if (address > capacity || length > capacity - address) {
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
	virtual ResultStatus Write(uint64 address, std::span<const uint8> data) = 0;
};
