#pragma once

#include <Utilities/DataTypes.h>
#include <Utilities/Memory/HeapManager.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace Memory {


enum class HeapManagerFault : uint8 {
	none,
	noMemory,         // one byte aligned to 8 is refused while every block is free
	impossibleSize,   // a block was given for a size that no memory holds: the arithmetic of the manager wraps around
	notAligned,       // a block has a smaller alignment than asked
	overlapping,      // a block shares bytes with a block in use
	dataChanged,      // the bytes of a block in use changed
	memoryLost,       // with every block back, the manager gives less than at the start
};


namespace Detail {


// The state of one block that the check holds. A slot with null data is empty. The generation counts the uses of the slot, so that
// the pattern of a use differs from the pattern of the use before it.
struct HeapCheckSlot {
	void* data = nullptr;
	std::size_t size = 0U;
	uint8 generation = 0U;
};


// The free memory that a measure found: the largest block, and how many blocks of one size the manager holds together.
struct HeapCheckMeasure {
	std::size_t largestBytes = 0U;
	std::size_t blockCount = 0U;
};


// The xorshift32 generator. Its seed is fixed.
struct HeapCheckRandom {
	uint32 state = 2463534242U;

	uint32 Next() {
		state ^= state << 13U;
		state ^= state >> 17U;
		state ^= state << 5U;
		return state;
	}
};


// The measure searches the largest block from 2^19 down, so its answer is below 2^20, which is 1 MiB.
inline constexpr std::size_t LargestBlockBits = 20U;


inline std::uintptr_t AddressOf(const void* data) {
	return reinterpret_cast<std::uintptr_t>(data);
}


// A size that the compiler does not know. The sizes at the top of std::size_t go through it, so that the compiler does not tell a
// manager that wraps std::malloc that it asks for a block larger than the address space.
inline std::size_t HideSize(std::size_t size) {
	volatile std::size_t hidden = size;
	return hidden;
}


inline bool IsAligned(const void* data, std::size_t alignment) {
	return (AddressOf(data) & (static_cast<std::uintptr_t>(alignment) - 1U)) == 0U;
}


// Two blocks share a byte when the start of one lies inside the other. Each subtraction runs only where it does not go below zero,
// so no sum wraps around at the top of memory.
inline bool BlocksOverlap(const void* first, std::size_t firstSize, const void* second, std::size_t secondSize) {
	std::uintptr_t firstAddress = AddressOf(first);
	std::uintptr_t secondAddress = AddressOf(second);
	if (firstAddress >= secondAddress) {
		return firstAddress - secondAddress < secondSize;
	}

	return secondAddress - firstAddress < firstSize;
}


// The pattern of a use of a slot. Position 0 of the block holds this byte, and position i holds it plus i (see ByteOf). Two uses of one
// slot in a row have different patterns, because 157 is not a multiple of 256. Patterns of different slots can be equal.
inline uint8 PatternOf(std::size_t slotIndex, uint8 generation) {
	return static_cast<uint8>(slotIndex + static_cast<std::size_t>(generation) * 157U);
}


// The byte at a position of a block that is filled with a pattern. Neighbouring positions hold different bytes, so a block with a
// byte moved or cleared inside it is seen.
inline uint8 ByteOf(uint8 pattern, std::size_t index) {
	return static_cast<uint8>(pattern + index);
}


inline void FillBlock(void* data, std::size_t size, uint8 pattern) {
	uint8* bytes = static_cast<uint8*>(data);
	for (std::size_t index = 0U; index < size; index++) {
		bytes[index] = ByteOf(pattern, index);
	}
}


inline bool BlockHoldsPattern(const void* data, std::size_t size, uint8 pattern) {
	const uint8* bytes = static_cast<const uint8*>(data);
	for (std::size_t index = 0U; index < size; index++) {
		if (bytes[index] != ByteOf(pattern, index)) {
			return false;
		}
	}

	return true;
}


// One byte aligned to 8 must be given while every block is free.
template <typename ManagerType>
HeapManagerFault CheckFirstByte(ManagerType& manager) {
	void* block = manager.Take(1U, 8U);
	if (block == nullptr) {
		return HeapManagerFault::noMemory;
	}

	if (!IsAligned(block, 8U)) {
		return HeapManagerFault::notAligned;
	}

	manager.Give(block, 1U);
	return HeapManagerFault::none;
}


// A manager refuses every size at the top of std::size_t, with the alignments 8 and 64.
template <typename ManagerType>
HeapManagerFault RefuseImpossibleSizes(ManagerType& manager) {
	const std::size_t top = std::numeric_limits<std::size_t>::max();
	const std::array<std::size_t, 6U> sizes = {
		HideSize(top),
		HideSize(top - 6U),
		HideSize(top - 30U),
		HideSize(top - 62U),
		HideSize(top - 254U),
		HideSize(top / 2U + 1U),
	};
	const std::array<std::size_t, 2U> alignments = {8U, 64U};

	for (std::size_t size : sizes) {
		for (std::size_t alignment : alignments) {
			if (manager.Take(size, alignment) != nullptr) {
				return HeapManagerFault::impossibleSize;
			}
		}
	}

	return HeapManagerFault::none;
}


// The largest block aligned to 8 that the manager gives. The search sets one bit at a time, from the top bit down, and keeps a bit
// when the block with it is given. Each block that is given is given back at once.
template <typename ManagerType>
std::size_t MeasureLargestBlock(ManagerType& manager) {
	std::size_t largest = 0U;
	for (std::size_t bit = LargestBlockBits; bit > 0U; bit--) {
		std::size_t candidate = largest | (std::size_t{1U} << (bit - 1U));
		void* block = manager.Take(candidate, 8U);
		if (block != nullptr) {
			manager.Give(block, candidate);
			largest = candidate;
		}
	}

	return largest;
}


// Takes blocks of blockBytes into the empty slots, until the manager refuses or the slots are full. Returns how many it took.
template <typename ManagerType, std::size_t BlockCount>
std::size_t TakeBlocksIntoSlots(ManagerType& manager, std::array<HeapCheckSlot, BlockCount>& slots, std::size_t blockBytes) {
	std::size_t taken = 0U;
	for (HeapCheckSlot& slot : slots) {
		void* block = manager.Take(blockBytes, 8U);
		if (block == nullptr) {
			break;
		}

		slot.data = block;
		slot.size = blockBytes;
		taken++;
	}

	return taken;
}


// Gives back every block that a slot holds, without a check of its bytes. Only the measure uses it.
template <typename ManagerType, std::size_t BlockCount>
void GiveAllSlots(ManagerType& manager, std::array<HeapCheckSlot, BlockCount>& slots) {
	for (HeapCheckSlot& slot : slots) {
		if (slot.data != nullptr) {
			manager.Give(slot.data, slot.size);
			slot.data = nullptr;
			slot.size = 0U;
		}
	}
}


// Measures the free memory: the largest block, then how many blocks of blockBytes the manager holds together. Every block is given back.
template <typename ManagerType, std::size_t BlockCount>
HeapCheckMeasure MeasureFreeMemory(ManagerType& manager, std::array<HeapCheckSlot, BlockCount>& slots, std::size_t blockBytes) {
	HeapCheckMeasure measure;
	measure.largestBytes = MeasureLargestBlock(manager);
	measure.blockCount = TakeBlocksIntoSlots(manager, slots, blockBytes);
	GiveAllSlots(manager, slots);
	return measure;
}


// True when the free memory at the end is less than at the start, in the largest block or in the number of blocks.
inline bool MemoryLost(const HeapCheckMeasure& start, const HeapCheckMeasure& end) {
	return end.largestBytes < start.largestBytes || end.blockCount < start.blockCount;
}


// Takes a block for an empty slot: a size from 1 to largestBytes and an alignment from 1 to 64. The block is checked for its
// alignment and for overlap with every block in use, and then filled. A refusal leaves the slot empty.
template <typename ManagerType, std::size_t BlockCount>
HeapManagerFault TakeIntoSlot(
	ManagerType& manager,
	std::array<HeapCheckSlot, BlockCount>& slots,
	std::size_t slotIndex,
	std::size_t largestBytes,
	HeapCheckRandom& generator)
{
	std::size_t size = 1U + static_cast<std::size_t>(generator.Next()) % largestBytes;
	std::size_t alignment = std::size_t{1U} << (generator.Next() % 7U);

	void* block = manager.Take(size, alignment);
	if (block == nullptr) {
		return HeapManagerFault::none;
	}

	if (!IsAligned(block, alignment)) {
		return HeapManagerFault::notAligned;
	}

	for (const HeapCheckSlot& other : slots) {
		if (other.data != nullptr && BlocksOverlap(block, size, other.data, other.size)) {
			return HeapManagerFault::overlapping;
		}
	}

	HeapCheckSlot& slot = slots[slotIndex];
	slot.generation = static_cast<uint8>(slot.generation + 1U);
	slot.data = block;
	slot.size = size;
	FillBlock(block, size, PatternOf(slotIndex, slot.generation));
	return HeapManagerFault::none;
}


// Checks that the bytes of a slot still hold the pattern of its use, then gives the block back and empties the slot.
template <typename ManagerType>
HeapManagerFault ReleaseSlot(ManagerType& manager, HeapCheckSlot& slot, std::size_t slotIndex) {
	if (!BlockHoldsPattern(slot.data, slot.size, PatternOf(slotIndex, slot.generation))) {
		return HeapManagerFault::dataChanged;
	}

	manager.Give(slot.data, slot.size);
	slot.data = nullptr;
	slot.size = 0U;
	return HeapManagerFault::none;
}


// Each step picks one slot. An empty slot takes a block, and a used slot releases its block.
template <typename ManagerType, std::size_t BlockCount>
HeapManagerFault RunRandomSteps(
	ManagerType& manager,
	std::array<HeapCheckSlot, BlockCount>& slots,
	std::size_t largestBytes,
	uint32 steps)
{
	HeapCheckRandom generator;
	for (uint32 step = 0U; step < steps; step++) {
		std::size_t slotIndex = static_cast<std::size_t>(generator.Next()) % BlockCount;

		HeapManagerFault fault = HeapManagerFault::none;
		if (slots[slotIndex].data == nullptr) {
			fault = TakeIntoSlot(manager, slots, slotIndex, largestBytes, generator);
		} else {
			fault = ReleaseSlot(manager, slots[slotIndex], slotIndex);
		}

		if (fault != HeapManagerFault::none) {
			return fault;
		}
	}

	return HeapManagerFault::none;
}


// Releases every block that is in use, and checks its bytes first.
template <typename ManagerType, std::size_t BlockCount>
HeapManagerFault ReleaseAllSlots(ManagerType& manager, std::array<HeapCheckSlot, BlockCount>& slots) {
	for (std::size_t slotIndex = 0U; slotIndex < BlockCount; slotIndex++) {
		if (slots[slotIndex].data != nullptr) {
			HeapManagerFault fault = ReleaseSlot(manager, slots[slotIndex], slotIndex);
			if (fault != HeapManagerFault::none) {
				return fault;
			}
		}
	}

	return HeapManagerFault::none;
}


}


// Checks a manager against the contract of HeapManager and returns the first rule that it breaks, or none. The check takes and gives
// blocks through the manager, in this order: one byte aligned to 8, the sizes at the top of std::size_t (each one must be refused), the
// free memory, the random steps, every block given back, and the free memory again.
//
// The random steps use a fixed seed, so a run is the same on every host. Each step picks one of BlockCount slots. An empty slot takes a
// block of 1 to largestBytes bytes with an alignment of 1, 2, 4, 8, 16, 32 or 64, and a refusal is allowed. The new block is checked for
// its alignment and against every block in use before its bytes are filled. A used slot checks the bytes of its block and gives it back.
//
// The state is one slot per block, 12 bytes on a 32-bit CPU and 24 bytes on a 64-bit host. On a Cortex-M4 at -Os with GCC 15.2, the default
// of 16 slots takes about 310 bytes of stack, and the check with a small cell manager adds about 945 bytes of text.
// BlockCount times largestBytes should be near the free memory of the manager or above it, so that refusals happen too.
//
// Blocks that other code holds are allowed during the check, as long as nobody else takes or gives a block while it runs: the check
// does not change their bytes. A manager must not be used after a fault, because the check gives nothing back once it has found one.
template <std::size_t BlockCount = 16U, HeapManager ManagerType>
HeapManagerFault CheckHeapManager(ManagerType& manager, std::size_t largestBytes = 64U, uint32 steps = 2000U) {
	static_assert(BlockCount > 0U, "CheckHeapManager needs at least one slot");

	if (largestBytes == 0U) {
		largestBytes = 1U;
	}

	std::array<Detail::HeapCheckSlot, BlockCount> slots {};

	HeapManagerFault fault = Detail::CheckFirstByte(manager);
	if (fault != HeapManagerFault::none) {
		return fault;
	}

	fault = Detail::RefuseImpossibleSizes(manager);
	if (fault != HeapManagerFault::none) {
		return fault;
	}

	Detail::HeapCheckMeasure start = Detail::MeasureFreeMemory(manager, slots, largestBytes);

	fault = Detail::RunRandomSteps(manager, slots, largestBytes, steps);
	if (fault != HeapManagerFault::none) {
		return fault;
	}

	fault = Detail::ReleaseAllSlots(manager, slots);
	if (fault != HeapManagerFault::none) {
		return fault;
	}

	Detail::HeapCheckMeasure end = Detail::MeasureFreeMemory(manager, slots, largestBytes);
	if (Detail::MemoryLost(start, end)) {
		return HeapManagerFault::memoryLost;
	}

	return HeapManagerFault::none;
}


}
