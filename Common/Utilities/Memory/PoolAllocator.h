#pragma once

#include <cstdint>
#include <cstddef>
#include <new>
#include <Utilities/Memory/IAllocator.h>
#include <Utilities/Memory/IPinnedAllocator.h>

namespace Memory {


// The pinned blocks of a pool. A pool built with PinnedBlocks false has the empty form: no pinned code, no pinned flags, and no
// IPinnedAllocator base. The form with PinnedBlocks true takes the free list of the pool, so a pinned block comes from the same
// blocks as a handle.
template <typename PoolType, std::size_t BlockCount, bool PinnedBlocks>
class PoolPinnedPart {
};


template <typename PoolType, std::size_t BlockCount>
class PoolPinnedPart<PoolType, BlockCount, true> : public IPinnedAllocator {
private:
	bool pinned_[BlockCount] = {};

public:
	// Takes the first free block whose address has the alignment. The block is not handed out by the handle path while it is
	// pinned. Returns nullptr when the size is above the block size, the alignment is not a power of two, or no free block has
	// the alignment.
	void* AllocatePinned(std::size_t size, std::size_t alignment) override {
		PoolType& pool = static_cast<PoolType&>(*this);
		if (size > pool.GetBlockSize() || alignment == 0 || (alignment & (alignment - 1)) != 0) {
			return nullptr;
		}

		using FreeNode = typename PoolType::FreeNode;
		FreeNode* previous = nullptr;
		FreeNode* node = pool.freeList_;
		while (node != nullptr && (reinterpret_cast<std::uintptr_t>(node) & (alignment - 1)) != 0) {
			previous = node;
			node = node->next;
		}
		if (node == nullptr) {
			return nullptr;
		}

		if (previous == nullptr) {
			pool.freeList_ = node->next;
		} else {
			previous->next = node->next;
		}

		std::size_t blockIndex = (reinterpret_cast<uint8_t*>(node) - pool.pool_) / PoolType::kStride;
		pinned_[blockIndex] = true;
		pool.allocatedCount_++;
		return node;
	}


	// Gives back a block that AllocatePinned() returned. A pointer that is not the start of a pinned block is ignored, so a second
	// release of the same block does nothing.
	void ReleasePinned(void* data) override {
		PoolType& pool = static_cast<PoolType&>(*this);
		std::size_t blockIndex = 0;
		if (!BlockIndexOf(pool, data, blockIndex) || !pinned_[blockIndex]) {
			return;
		}

		pinned_[blockIndex] = false;
		using FreeNode = typename PoolType::FreeNode;
		FreeNode* node = static_cast<FreeNode*>(data);
		node->next = pool.freeList_;
		pool.freeList_ = node;
		pool.allocatedCount_--;
	}


private:
	// The index of the block that starts at data. Returns false when data is not the start of a block of the pool. The addresses
	// are compared as integers, so a pointer outside the pool is not subtracted from the pool's address.
	static bool BlockIndexOf(const PoolType& pool, const void* data, std::size_t& blockIndex) {
		std::uintptr_t start = reinterpret_cast<std::uintptr_t>(pool.pool_);
		std::uintptr_t address = reinterpret_cast<std::uintptr_t>(data);
		if (address < start) {
			return false;
		}

		std::size_t offset = address - start;
		if (offset >= PoolType::kStride * BlockCount || offset % PoolType::kStride != 0) {
			return false;
		}

		blockIndex = offset / PoolType::kStride;
		return true;
	}
};


// BlockSize is the minimum usable size of a block. Blocks are laid out at a stride
// rounded up to pointer alignment so the free list can live inside every free block.
// PinnedBlocks adds AllocatePinned() and ReleasePinned() (IPinnedAllocator). A pool without them has no pinned code.
template<std::size_t BlockSize, std::size_t BlockCount, bool PinnedBlocks = false>
class PoolAllocator
	: public IAllocator
	, public PoolPinnedPart<PoolAllocator<BlockSize, BlockCount, PinnedBlocks>, BlockCount, PinnedBlocks> {
    static_assert(BlockSize >= sizeof(void*), "BlockSize must be at least pointer-sized");

private:
    template <typename, std::size_t, bool>
    friend class PoolPinnedPart;

    struct FreeNode {
        FreeNode* next;
    };

    struct BlockEntry {
        Entry handleEntry;
        std::size_t blockIndex;
    };

	static constexpr std::size_t kAlignment = alignof(FreeNode);
	static constexpr std::size_t kStride = (BlockSize + kAlignment - 1) & ~(kAlignment - 1);

	alignas(kAlignment) uint8_t pool_[kStride * BlockCount] = {};
    BlockEntry entries_[BlockCount] = {};
    FreeNode* freeList_ = nullptr;
    std::size_t allocatedCount_ = 0;

public:
    PoolAllocator() {
        for (std::size_t i = BlockCount; i > 0; i--) {
			FreeNode* node = reinterpret_cast<FreeNode*>(pool_ + (i - 1) * kStride);
            node->next = freeList_;
            freeList_ = node;
        }
    }

    Handle Allocate(std::size_t size) override {
        if (size > BlockSize || !freeList_) return Handle();

        FreeNode* node = freeList_;
        freeList_ = node->next;

		std::size_t blockIndex = (reinterpret_cast<uint8_t*>(node) - pool_) / kStride;
        BlockEntry& be = entries_[blockIndex];
        be.handleEntry.Activate(node, size);
        be.blockIndex = blockIndex;

        allocatedCount_++;
        return Handle(&be.handleEntry);
    }

    void Deallocate(Handle& handle) override {
        if (!handle.IsValid()) return;

        void* data = handle.Data();
		std::size_t blockIndex = (static_cast<uint8_t*>(data) - pool_) / kStride;
        if (blockIndex >= BlockCount) return;

        FreeNode* node = reinterpret_cast<FreeNode*>(data);
        node->next = freeList_;
        freeList_ = node;

        handle.GetEntry()->Deactivate();
        handle = Handle{};
        allocatedCount_--;
    }

    Handle Reallocate(Handle& handle, std::size_t newSize) override {
        if (!handle.IsValid()) {
            return Allocate(newSize);
        }
        if (newSize <= BlockSize) {
            handle.GetEntry()->size = newSize;
            return handle;
        }
        return Handle();
    }

    std::size_t AllocatedCount() const { return allocatedCount_; }
    std::size_t FreeCount() const { return BlockCount - allocatedCount_; }
    std::size_t TotalBlocks() const { return BlockCount; }

    constexpr std::size_t GetBlockSize() const { return BlockSize; }
};

}
