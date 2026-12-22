#pragma once

#include <cstddef>

namespace Memory {


// Pinned blocks, for code that keeps a pointer to the data: a pinned block never moves until it is released. Only
// ReleasePinned() frees it. An allocator without pinned blocks does not derive from this interface, so a call to it is a
// compile error and not a refusal at run time. IAllocator does not change.
class IPinnedAllocator {
public:
	// Returns the data of a block of size bytes, aligned to alignment, which is a power of two. Returns nullptr when the
	// allocator has no such block.
	virtual void* AllocatePinned(std::size_t size, std::size_t alignment) = 0;

	// Frees a block that AllocatePinned() returned. nullptr and a pointer that is not a pinned block are ignored.
	virtual void ReleasePinned(void* data) = 0;

protected:
	// Not deleted through the base: the destructor is protected and non-virtual, as for IAllocator.
	~IPinnedAllocator() = default;
};


// Presents a heap of type HeapType as an IPinnedAllocator. The heap must outlive the adapter.
template <typename HeapType>
class PinnedAllocatorOf : public IPinnedAllocator {
private:
	HeapType& heap_;

public:
	explicit PinnedAllocatorOf(HeapType& heap)
		: heap_(heap) {
	}


	void* AllocatePinned(std::size_t size, std::size_t alignment) override {
		return heap_.AllocatePinned(size, alignment);
	}


	void ReleasePinned(void* data) override {
		heap_.ReleasePinned(data);
	}
};

}
