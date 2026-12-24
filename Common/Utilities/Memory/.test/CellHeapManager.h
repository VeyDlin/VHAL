#pragma once

#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstdint>
#include <cstring>

// The mistakes that the tests of the heap check are made with. Each one changes one part of the good manager.
enum class CellMistake : uint8 {
	none,
	alwaysRefuses,       // Take refuses every request
	wrapsCellCount,      // the cell count is (size + 31) / 32 with no check of the size, so a size at the top of std::size_t wraps
	ignoresAlignment,    // the alignment argument is ignored
	roundsSizeDown,      // the size is rounded down to whole cells
	clearsOneCellMore,   // Take clears one cell more than the block it gives
	linkBehindBlock,     // Give writes a list link behind the end of the block
	clearsBehindBlock,   // Give clears the 8 bytes behind the end of the block, where the next block may start
	givesOnlyFirstCell,  // Give frees the first cell of the block only
};


// A manager of 32 cells of 32 bytes. A bit map in a uint32 marks the free cells: a set bit is a free cell. The cells are aligned to 32.
// The storage has 32 bytes more than the cells, so that a mistake that writes behind the last cell stays inside the object.
template <CellMistake Mistake = CellMistake::none>
class CellHeapManager {
private:
	static constexpr std::size_t cellBytes = 32U;
	static constexpr std::size_t cellCount = 32U;
	static constexpr std::size_t guardBytes = 32U;

	alignas(32) std::byte storage[cellBytes * cellCount + guardBytes] {};
	std::uint32_t freeCells = 0xFFFFFFFFU;

public:
	void* Take(std::size_t size, std::size_t alignment) {
		if constexpr (Mistake == CellMistake::alwaysRefuses) {
			return nullptr;
		}

		if constexpr (Mistake != CellMistake::ignoresAlignment) {
			if (alignment > cellBytes) {
				return nullptr;
			}
		}

		if constexpr (Mistake != CellMistake::wrapsCellCount) {
			if (size > cellBytes * cellCount) {
				return nullptr;
			}
		}

		std::size_t cells = CellsFor(size);
		if (cells > cellCount) {
			return nullptr;
		}

		for (std::size_t first = 0U; first + cells <= cellCount; first++) {
			std::uint32_t mask = MaskOf(first, cells);
			if ((freeCells & mask) != mask) {
				continue;
			}

			freeCells &= ~mask;
			std::byte* block = &storage[first * cellBytes];
			if constexpr (Mistake == CellMistake::clearsOneCellMore) {
				std::memset(block, 0, (cells + 1U) * cellBytes);
			}

			return block;
		}

		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		std::size_t offset = reinterpret_cast<std::uintptr_t>(data) - reinterpret_cast<std::uintptr_t>(storage);
		std::size_t cells = CellsFor(size);

		if constexpr (Mistake == CellMistake::linkBehindBlock) {
			std::uintptr_t link = reinterpret_cast<std::uintptr_t>(data);
			std::memcpy(static_cast<std::byte*>(data) + size, &link, sizeof(link));
		}

		if constexpr (Mistake == CellMistake::clearsBehindBlock) {
			std::memset(static_cast<std::byte*>(data) + size, 0, 8U);
		}

		if constexpr (Mistake == CellMistake::givesOnlyFirstCell) {
			cells = 1U;
		}

		freeCells |= MaskOf(offset / cellBytes, cells);
	}


	// The number of cells in use.
	std::size_t BusyCells() const {
		std::size_t busy = 0U;
		for (std::size_t cell = 0U; cell < cellCount; cell++) {
			if ((freeCells & (std::uint32_t{1U} << cell)) == 0U) {
				busy++;
			}
		}
		return busy;
	}


private:
	static std::size_t CellsFor(std::size_t size) {
		if constexpr (Mistake == CellMistake::roundsSizeDown) {
			return size / cellBytes;
		} else {
			return (size + cellBytes - 1U) / cellBytes;
		}
	}


	static std::uint32_t MaskOf(std::size_t first, std::size_t cells) {
		std::uint32_t bits = (cells == cellCount) ? 0xFFFFFFFFU : static_cast<std::uint32_t>((1U << cells) - 1U);
		return bits << first;
	}
};
