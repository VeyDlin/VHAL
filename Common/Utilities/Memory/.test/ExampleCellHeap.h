#pragma once

#include <cstddef>
#include <cstdint>

// A manager of 32 cells of 32 bytes. A bit map marks the free cells: a set bit is a free cell. A block is a run of cells, so every
// block starts at a cell and is aligned to 32.
class ExampleCellHeap {
private:
	static constexpr std::size_t cellSize = 32U;
	static constexpr std::size_t cellCount = 32U;

	alignas(cellSize) std::uint8_t storage[cellSize * cellCount] = {};
	std::uint32_t freeCells = 0xFFFFFFFFU;


public:
	void* Take(std::size_t size, std::size_t alignment) {
		if (alignment > cellSize || size > cellSize * cellCount) {
			return nullptr;
		}

		std::size_t cells = (size + cellSize - 1U) / cellSize;
		std::size_t run = 0U;
		for (std::size_t cell = 0U; cell < cellCount; cell++) {
			run = ((freeCells >> cell) & 1U) != 0U ? run + 1U : 0U;
			if (run == cells) {
				std::size_t first = cell + 1U - cells;
				for (std::size_t mark = first; mark <= cell; mark++) {
					freeCells &= ~(1U << mark);
				}

				return &storage[first * cellSize];
			}
		}

		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		std::size_t first = static_cast<std::size_t>(static_cast<std::uint8_t*>(data) - storage) / cellSize;
		std::size_t cells = (size + cellSize - 1U) / cellSize;
		for (std::size_t mark = first; mark < first + cells; mark++) {
			freeCells |= 1U << mark;
		}
	}
};
