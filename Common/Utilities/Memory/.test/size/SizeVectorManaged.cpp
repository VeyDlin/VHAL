#include <Utilities/DataTypes.h>
#include <Utilities/Memory/ManagedHeap.h>
#include <Utilities/Memory/Vector.h>
#include <cstddef>

// One size program of a Vector<int> over a ManagedHeap, through the run-time allocator interface. The manager is a small one: runs of
// cells of a static arena, first fit. The vector starts with eight elements and grows with each push past them, so the image holds the
// growth path, the managed heap and the manager.


void System::Abort(const char*, const char*, uint32) {
}


bool System::IsInterrupt() {
	return false;
}


class SizeCells {
private:
	static constexpr std::size_t CellCount = 16;
	static constexpr std::size_t CellSize = 32;

	alignas(CellSize) static inline uint8 arena[CellCount * CellSize] = {};
	static inline bool used[CellCount] = {};


public:
	void* Take(std::size_t size, std::size_t alignment) {
		if (size > CellCount * CellSize || alignment > CellSize) {
			return nullptr;
		}

		std::size_t cells = (size + CellSize - 1) / CellSize;
		std::size_t run = 0;
		for (std::size_t cell = 0; cell < CellCount; cell++) {
			run = used[cell] ? 0 : run + 1;
			if (run == cells) {
				std::size_t first = cell + 1 - cells;
				for (std::size_t mark = first; mark <= cell; mark++) {
					used[mark] = true;
				}
				return arena + first * CellSize;
			}
		}
		return nullptr;
	}


	void Give(void* data, std::size_t size) {
		std::size_t first = static_cast<std::size_t>(static_cast<uint8*>(data) - arena) / CellSize;
		std::size_t cells = (size + CellSize - 1) / CellSize;
		for (std::size_t mark = first; mark < first + cells; mark++) {
			used[mark] = false;
		}
	}
};


static SizeCells sizeCells;
static Memory::ManagedHeap<SizeCells, 8> sizeHeap(sizeCells);


uint64 SizeRun(const uint8* data, std::size_t length) {
	Memory::Vector<int, 8, Memory::FromHeap<>> values(&sizeHeap);
	for (std::size_t index = 0; index < length; index++) {
		values.PushBack(static_cast<int>(data[index]));
	}

	uint64 sum = 0;
	for (std::size_t index = 0; index < values.Size(); index++) {
		sum += static_cast<uint64>(values[index]);
	}

	return sum;
}
