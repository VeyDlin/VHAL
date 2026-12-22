#include <Utilities/DataTypes.h>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Memory/PoolAllocator.h>
#include <cstddef>

// One size program of a PoolAllocator that is used through IAllocator only: no pinned call is made.


static Memory::PoolAllocator<32, 2> sizePool;


uint64 SizeRun(const uint8* data, std::size_t length) {
	Memory::IAllocator& allocator = sizePool;
	Memory::Handle first = allocator.Allocate(static_cast<std::size_t>(data[0] & 31U));
	Memory::Handle second = allocator.Allocate(length);
	Memory::Handle resized = allocator.Reallocate(first, 16U);

	uint64 sum = static_cast<uint64>(resized.Size()) + static_cast<uint64>(second.Size());
	allocator.Deallocate(resized);
	allocator.Deallocate(second);
	return sum + length;
}
