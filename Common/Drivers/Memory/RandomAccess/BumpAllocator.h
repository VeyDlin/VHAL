#pragma once
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <Utilities/Result/Result.h>


// A bump allocator over a usable range of a random-access memory. The addresses come in construction order and none is reused.
// The allocator only hands out addresses: the memory's Read and Write are the data path, so the allocator is not part of the
// memory contract.
namespace RandomAccess {
	class BumpAllocator {
	private:
		IRandomAccessMemory &memory;
		uint32 next = 0;
		uint32 end = 0;


	public:
		BumpAllocator(IRandomAccessMemory &memoryRef, MemoryRange range):
			memory(memoryRef),
			next(range.start),
			end(range.end)
		{

		}


		// The memory the addresses refer to.
		IRandomAccessMemory& GetMemory() const {
			return memory;
		}


		// Reserves size bytes after the last reserved byte. outOfRange when the range is not inside the memory or the size does
		// not fit; a refused allocation leaves the next address unchanged. An empty allocation is accepted, even at the end.
		Result<uint32> Allocate(uint32 size) {
			uint32 capacity = memory.GetCapacity();

			if (next > end || end > capacity) {
				return ResultStatus::outOfRange;
			}

			if (size > end - next) {
				return ResultStatus::outOfRange;
			}

			uint32 address = next;
			next += size;
			return address;
		}
	};
};
