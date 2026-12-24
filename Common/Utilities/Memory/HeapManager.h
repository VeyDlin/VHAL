#pragma once

#include <concepts>
#include <cstddef>

namespace Memory {


// A heap algorithm written by the user. ManagedHeap makes a heap of it that serves every container.
//
// Take() returns the address of size bytes aligned to alignment, or nullptr when the manager has no such block. The size is never 0 and
// the alignment is a power of two. A refusal is always allowed. A block with a smaller alignment is not. A size near the top of
// std::size_t is refused: the arithmetic of the manager must not wrap around.
//
// Give() returns a block, with the size that Take() got. The block stays at its address, and the manager does not touch its bytes, from
// Take() to Give(). When every block is back, the manager can give the same blocks again.
//
// The manager needs no lock of its own: ManagedHeap calls it under its lock policy.
template <typename ManagerType>
concept HeapManager = requires(ManagerType& manager, void* data, std::size_t size, std::size_t alignment) {
	{ manager.Take(size, alignment) } -> std::same_as<void*>;
	{ manager.Give(data, size) } -> std::same_as<void>;
};

}
