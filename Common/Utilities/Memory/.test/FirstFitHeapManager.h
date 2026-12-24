#pragma once

#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstdint>

// A first-fit manager over a buffer of 2048 bytes, aligned to 64. The free memory is a list of ranges, sorted by offset. Take walks the
// list and uses the first range where the aligned start leaves room for the block. The bytes before the aligned start stay free, as a
// range of their own, and so do the bytes after the block. Give inserts the block into the list. With MergeNeighbours true, the block
// joins the free ranges that touch it, so the list keeps the free memory in as few ranges as it can. The false value is a mistake: the
// ranges then never join, and the largest block shrinks once the blocks are back.
//
// The list holds at most 32 ranges. Take refuses when 30 blocks are in use, so that the ranges that the list holds with merging fit.
template <bool MergeNeighbours = true>
class FirstFitHeapManager {
private:
	struct Range {
		std::size_t offset;
		std::size_t size;
	};

	static constexpr std::size_t bufferBytes = 2048U;
	static constexpr std::size_t maxBlocks = 30U;
	static constexpr std::size_t rangeCapacity = 32U;

	alignas(64) std::byte buffer[bufferBytes];
	Range ranges[rangeCapacity] {};
	std::size_t rangeCount = 1U;
	std::size_t blockCount = 0U;

public:
	FirstFitHeapManager() {
		ranges[0] = Range{0U, bufferBytes};
	}


	void* Take(std::size_t size, std::size_t alignment) {
		if (size > bufferBytes || alignment > 64U || blockCount == maxBlocks) {
			return nullptr;
		}

		std::uintptr_t bufferAddress = reinterpret_cast<std::uintptr_t>(buffer);
		for (std::size_t index = 0U; index < rangeCount; index++) {
			Range range = ranges[index];
			std::uintptr_t rangeStart = bufferAddress + range.offset;
			std::uintptr_t alignedStart = (rangeStart + alignment - 1U) & ~(alignment - 1U);
			std::size_t front = alignedStart - rangeStart;
			if (front + size > range.size) {
				continue;
			}

			std::size_t back = range.size - front - size;
			std::size_t pieces = (front > 0U ? 1U : 0U) + (back > 0U ? 1U : 0U);
			if (rangeCount - 1U + pieces > rangeCapacity) {
				return nullptr;
			}

			EraseRange(index);
			if (back > 0U) {
				InsertRange(index, Range{range.offset + front + size, back});
			}

			if (front > 0U) {
				InsertRange(index, Range{range.offset, front});
			}

			blockCount++;
			return &buffer[range.offset + front];
		}

		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		std::size_t offset = reinterpret_cast<std::uintptr_t>(data) - reinterpret_cast<std::uintptr_t>(buffer);
		blockCount--;
		if (rangeCount == rangeCapacity) {
			return;
		}

		std::size_t index = 0U;
		while (index < rangeCount && ranges[index].offset < offset) {
			index++;
		}

		InsertRange(index, Range{offset, size});
		if constexpr (MergeNeighbours) {
			MergeAround(index);
		}
	}


private:
	void EraseRange(std::size_t index) {
		for (std::size_t next = index + 1U; next < rangeCount; next++) {
			ranges[next - 1U] = ranges[next];
		}

		rangeCount--;
	}


	void InsertRange(std::size_t index, Range range) {
		for (std::size_t next = rangeCount; next > index; next--) {
			ranges[next] = ranges[next - 1U];
		}

		ranges[index] = range;
		rangeCount++;
	}


	void MergeAround(std::size_t index) {
		if (index + 1U < rangeCount && ranges[index].offset + ranges[index].size == ranges[index + 1U].offset) {
			ranges[index].size += ranges[index + 1U].size;
			EraseRange(index + 1U);
		}

		if (index > 0U && ranges[index - 1U].offset + ranges[index - 1U].size == ranges[index].offset) {
			ranges[index - 1U].size += ranges[index].size;
			EraseRange(index);
		}
	}
};
