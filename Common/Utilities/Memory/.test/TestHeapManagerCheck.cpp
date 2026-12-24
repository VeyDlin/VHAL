#include <VhalCheck.h>
#include <Utilities/Memory/HeapManagerCheck.h>
#include "CellHeapManager.h"
#include "ExampleCellHeap.h"
#include "FirstFitHeapManager.h"

#include <cstddef>
#include <cstring>
#include <new>


// Host tests of CheckHeapManager. Good managers give no fault with the default arguments and with other ones. Each broken manager, made
// from a good one by one mistake, gives exactly the fault of that mistake.


namespace {


// A manager over the aligned operator new. Give gets no alignment, so every block is taken with the largest alignment that is allowed. A
// size above 1 MiB is refused here, since the address sanitizer ends the program for a size that no memory holds.
class AlignedNewHeapManager {
public:
	void* Take(std::size_t size, std::size_t alignment) {
		if (alignment > 64U || size > (1U << 20U)) {
			return nullptr;
		}

		return ::operator new(size, std::align_val_t{64U}, std::nothrow);
	}

	void Give(void* data, std::size_t size) {
		::operator delete(data, size, std::align_val_t{64U});
	}
};


// The check with the default arguments and with the other rows of the tests. Returns the first fault of the rows, or none.
template <typename ManagerType>
Memory::HeapManagerFault CheckWithEveryArgument(ManagerType& manager) {
	Memory::HeapManagerFault faults[] = {
		Memory::CheckHeapManager(manager),
		Memory::CheckHeapManager<4U>(manager, 64U),
		Memory::CheckHeapManager<32U>(manager, 64U),
		Memory::CheckHeapManager<16U>(manager, 1U),
		Memory::CheckHeapManager<16U>(manager, 200U),
	};

	for (Memory::HeapManagerFault fault : faults) {
		if (fault != Memory::HeapManagerFault::none) {
			return fault;
		}
	}

	return Memory::HeapManagerFault::none;
}


}


void CellManagerGivesNoFault() {
	CellHeapManager<> cells;
	VHAL_CHECK_EQ(CheckWithEveryArgument(cells), Memory::HeapManagerFault::none);
}


// The manager of the wiki page, word for word in ExampleCellHeap.h.
void ExampleCellHeapGivesNoFault() {
	ExampleCellHeap cells;
	VHAL_CHECK_EQ(CheckWithEveryArgument(cells), Memory::HeapManagerFault::none);
}


void FirstFitManagerGivesNoFault() {
	FirstFitHeapManager<> manager;
	VHAL_CHECK_EQ(CheckWithEveryArgument(manager), Memory::HeapManagerFault::none);
}


void AlignedNewManagerGivesNoFault() {
	AlignedNewHeapManager manager;
	VHAL_CHECK_EQ(CheckWithEveryArgument(manager), Memory::HeapManagerFault::none);
}


void CheckTwiceInARowGivesNoFault() {
	FirstFitHeapManager<> manager;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(manager), Memory::HeapManagerFault::none);
	VHAL_CHECK_EQ(Memory::CheckHeapManager(manager), Memory::HeapManagerFault::none);
}


// The test holds one block while the check runs: the check takes other memory, so the bytes of the block do not change.
void CheckKeepsBytesOfHeldBlock() {
	FirstFitHeapManager<> manager;
	void* held = manager.Take(40U, 8U);
	VHAL_CHECK(held != nullptr);
	std::memset(held, 0x5A, 40U);

	VHAL_CHECK_EQ(Memory::CheckHeapManager(manager), Memory::HeapManagerFault::none);

	const uint8* bytes = static_cast<const uint8*>(held);
	bool unchanged = true;
	for (std::size_t index = 0U; index < 40U; index++) {
		if (bytes[index] != 0x5AU) {
			unchanged = false;
		}
	}

	VHAL_CHECK(unchanged);
	manager.Give(held, 40U);
}


void RefusingManagerGivesNoMemory() {
	CellHeapManager<CellMistake::alwaysRefuses> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::noMemory);
}


void SizeWrappingManagerGivesImpossibleSize() {
	CellHeapManager<CellMistake::wrapsCellCount> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::impossibleSize);
}


void IgnoredAlignmentGivesNotAligned() {
	CellHeapManager<CellMistake::ignoresAlignment> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::notAligned);
}


void RoundedSizeGivesOverlapping() {
	CellHeapManager<CellMistake::roundsSizeDown> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::overlapping);
}


void ClearingTakeGivesDataChanged() {
	CellHeapManager<CellMistake::clearsOneCellMore> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::dataChanged);
}


void LinkBehindBlockGivesDataChanged() {
	CellHeapManager<CellMistake::linkBehindBlock> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::dataChanged);
}


// Give clears 8 bytes behind the block, where a block in use may start. The check must see the change of those bytes.
void ClearedNeighbourGivesDataChanged() {
	CellHeapManager<CellMistake::clearsBehindBlock> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::dataChanged);
}


void FirstCellOnlyGivesMemoryLost() {
	CellHeapManager<CellMistake::givesOnlyFirstCell> cells;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(cells), Memory::HeapManagerFault::memoryLost);
}


void FirstFitWithoutMergeGivesMemoryLost() {
	FirstFitHeapManager<false> manager;
	VHAL_CHECK_EQ(Memory::CheckHeapManager(manager), Memory::HeapManagerFault::memoryLost);
}


int main() {
	CellManagerGivesNoFault();
	ExampleCellHeapGivesNoFault();
	FirstFitManagerGivesNoFault();
	AlignedNewManagerGivesNoFault();
	CheckTwiceInARowGivesNoFault();
	CheckKeepsBytesOfHeldBlock();
	RefusingManagerGivesNoMemory();
	SizeWrappingManagerGivesImpossibleSize();
	IgnoredAlignmentGivesNotAligned();
	RoundedSizeGivesOverlapping();
	ClearingTakeGivesDataChanged();
	LinkBehindBlockGivesDataChanged();
	ClearedNeighbourGivesDataChanged();
	FirstCellOnlyGivesMemoryLost();
	FirstFitWithoutMergeGivesMemoryLost();

	return VhalCheck::Finish("TestHeapManagerCheck");
}
