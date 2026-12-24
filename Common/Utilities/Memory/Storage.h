#pragma once

#include <System/System.h>
#include <Utilities/Memory/IAllocator.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace Memory {


// Storage policies for a container. A container takes one as its last template argument and holds the storage as a member.
//
// A policy provides two storages:
//
//     typename Policy::template Storage<ElementType, Capacity>            // for a container that assigns its slots
//     typename Policy::template ContainerStorage<ElementType, Capacity>   // for a container that constructs its elements
//
// Storage is used by RingBuffer, PacketQueue and the VUB buffers: the slots are assigned, so a slot holds a constructed element
// from the start. ContainerStorage is used by Vector and String: only the elements up to Size() are constructed, and the rest of
// the memory holds no object.
//
// Both have Ready(), which is false when the storage has no memory, and Data(), which points to Capacity elements only while
// Ready() is true. A container refuses its writes while Ready() is false, and a container that is not ready holds no elements.
//
// A ContainerStorage also has Capacity(), the elements it can hold now, and Reserve(newCapacity), which returns true when the
// storage holds that many elements. Inside and External never grow; FromHeap grows by reallocating its block. ContainerStorage
// has the static constant Growth: false for Inside and External, the policy argument for FromHeap.


// The elements are a member array of the container. This is the default policy.
struct Inside {
	template <typename ElementType, std::size_t Capacity>
	class Storage {
	public:
		constexpr bool Ready() const {
			return true;
		}


		ElementType* Data() {
			return items.data();
		}


		const ElementType* Data() const {
			return items.data();
		}


		// The number of elements the storage holds, which is its capacity.
		constexpr std::size_t Size() const {
			return Capacity;
		}


	private:
		std::array<ElementType, Capacity> items;
	};


	// The memory of Capacity elements in the container. The elements are not constructed: Vector constructs and destroys them.
	// A vector over Inside is always ready, and it cannot grow past Capacity.
	template <typename ElementType, std::size_t CapacityLimit>
	class ContainerStorage {
	public:
		static constexpr bool Growth = false;


		constexpr ContainerStorage() = default;


		constexpr bool Ready() const {
			return true;
		}


		constexpr std::size_t Capacity() const {
			return CapacityLimit;
		}


		ElementType* Data() {
			return reinterpret_cast<ElementType*>(items.data());
		}


		const ElementType* Data() const {
			return reinterpret_cast<const ElementType*>(items.data());
		}


		// A copy of the container keeps its own memory, so the empty storage of the same shape is all it needs.
		ContainerStorage CopyFor(std::size_t) const {
			return ContainerStorage();
		}


		// The memory is the object's own array, so it cannot grow. The container refuses before it asks.
		bool Reserve(std::size_t) {
			return false;
		}


		// The storage has no allocator: a copy takes the storage of the source container.
		constexpr bool HasAllocator() const {
			return false;
		}


	private:
		alignas(ElementType) std::array<std::byte, sizeof(ElementType) * CapacityLimit> items = {};
	};
};


// The elements are a block of an allocator. AllocatorType is the heap type, called directly, or IAllocator, chosen at run time.
// Grow is whether the block may be replaced with a larger one when the container asks for more elements than it holds.
//
// The block is taken when the storage is constructed and released when it is destroyed. The allocator must outlive the storage.
// The block of a container is a movable block: a heap defragmentation may move it, and Data() names its current address. An
// allocator that cannot give a block aligned for ElementType leaves the storage not ready.
template <typename AllocatorType = IAllocator, bool Grow = true>
struct FromHeap {
	template <typename ElementType, std::size_t CapacityLimit>
	class ContainerStorage {
	public:
		static constexpr bool Growth = Grow;


		ContainerStorage() = default;


		explicit ContainerStorage(AllocatorType* allocator)
			: allocator(allocator) {
			Allocate(CapacityLimit);
		}


		ContainerStorage(const ContainerStorage&) = delete;
		ContainerStorage& operator=(const ContainerStorage&) = delete;


		// A move takes the block: the source keeps no block and is not ready.
		ContainerStorage(ContainerStorage&& other) noexcept
			: handle(other.handle)
			, allocator(other.allocator)
			, capacity(other.capacity)
			, ready(other.ready) {
			other.handle = Handle();
			other.capacity = 0;
			other.ready = false;
		}


		ContainerStorage& operator=(ContainerStorage&& other) noexcept {
			if (this != &other) {
				Release();
				handle = other.handle;
				allocator = other.allocator;
				capacity = other.capacity;
				ready = other.ready;
				other.handle = Handle();
				other.capacity = 0;
				other.ready = false;
			}

			return *this;
		}


		~ContainerStorage() {
			Release();
		}


		// True when the storage has its memory: once the block it was built for is there, or when it was built for no elements
		// and an allocator can still give a block. False when the allocator refused the block, and then the container holds no
		// elements and refuses every write.
		bool Ready() const {
			return ready;
		}


		ElementType* Data() {
			return static_cast<ElementType*>(handle.Data());
		}


		const ElementType* Data() const {
			return static_cast<const ElementType*>(handle.Data());
		}


		std::size_t Capacity() const {
			return capacity;
		}


		AllocatorType* Allocator() const {
			return allocator;
		}


		bool HasAllocator() const {
			return allocator != nullptr;
		}


		// An empty storage that can hold wanted elements and takes its block from the same allocator. Not ready when the
		// allocator refuses it. Used to copy a container.
		ContainerStorage CopyFor(std::size_t wanted) const {
			return ContainerStorage(allocator, wanted);
		}


		// Makes room for wanted elements. Returns false, with the elements and the capacity unchanged, when the policy does not
		// grow or the allocator refuses the larger block.
		bool Reserve(std::size_t wanted) {
			if (wanted <= capacity) {
				return true;
			}
			if (!Grow || allocator == nullptr || wanted > static_cast<std::size_t>(-1) / sizeof(ElementType)) {
				return false;
			}

			Handle fresh = allocator->Reallocate(handle, wanted * sizeof(ElementType));
			if (!fresh.IsValid()) {
				return false;
			}

			handle = fresh;
			capacity = wanted;
			ready = true;
			return true;
		}


	private:
		Handle handle;
		AllocatorType* allocator = nullptr;
		std::size_t capacity = 0;
		bool ready = false;


		ContainerStorage(AllocatorType* allocator, std::size_t wanted)
			: allocator(allocator) {
			Allocate(wanted);
		}


		void Allocate(std::size_t wanted) {
			if (allocator == nullptr || wanted > static_cast<std::size_t>(-1) / sizeof(ElementType)) {
				return;
			}

			if (wanted == 0) {
				ready = true;
				return;
			}

			Handle fresh = allocator->Allocate(wanted * sizeof(ElementType));
			if (!fresh.IsValid()) {
				return;
			}

			if (reinterpret_cast<std::uintptr_t>(fresh.Data()) % alignof(ElementType) != 0) {
				allocator->Deallocate(fresh);
				return;
			}

			handle = fresh;
			capacity = wanted;
			ready = true;
		}


		void Release() {
			if (handle.IsValid() && allocator != nullptr) {
				allocator->Deallocate(handle);
			}
			handle = Handle();
			capacity = 0;
			ready = false;
		}
	};
};


// The elements are a pinned block of the heap. The heap is a static object with AllocatePinned(), ReleasePinned() and IsConstructed(),
// which are Memory::Heap and Memory::ManagedHeap. The block is taken when the
// container is constructed and released when it is destroyed. A pinned block does not move, so an interrupt or DMA may use it.
//
// The heap must be constructed before the container and destroyed after it, because the destructor gives the block back to the
// heap. A static container in another translation unit may be constructed first,
// so a debug build asserts that the heap is constructed. A container is therefore a function-local static, or is created after
// the heap is initialised in main.
template <auto& heap>
struct PinnedFromHeap {
	template <typename ElementType, std::size_t Capacity>
	class Storage {
	public:
		Storage()
			: items(Allocate()) {
		}


		Storage(const Storage&) = delete;
		Storage& operator=(const Storage&) = delete;


		// A move takes the block: the source keeps no block and is not ready.
		Storage(Storage&& other) noexcept
			: items(other.items) {
			other.items = nullptr;
		}


		Storage& operator=(Storage&& other) noexcept {
			if (this != &other) {
				Release();
				items = other.items;
				other.items = nullptr;
			}

			return *this;
		}


		~Storage() {
			Release();
		}


		ElementType* Data() {
			return items;
		}


		const ElementType* Data() const {
			return items;
		}


		bool Ready() const {
			return items != nullptr;
		}


	private:
		ElementType* items;


		static ElementType* Allocate() {
			SystemAssert(heap.IsConstructed(), "a PinnedFromHeap container is built before its heap");
			return static_cast<ElementType*>(heap.AllocatePinned(sizeof(ElementType) * Capacity, alignof(ElementType)));
		}


		void Release() {
			if (items != nullptr) {
				heap.ReleasePinned(items);
				items = nullptr;
			}
		}
	};
};


// The elements are in memory that the caller gives. The span must hold at least Capacity elements, or the storage is not ready.
// The caller keeps the memory for the life of the container.
struct External {
	template <typename ElementType, std::size_t Capacity>
	class Storage {
	public:
		explicit Storage(std::span<ElementType> memory)
			: items(memory.data())
			, size(memory.size()) {
		}


		bool Ready() const {
			return size >= Capacity;
		}


		ElementType* Data() {
			return items;
		}


		const ElementType* Data() const {
			return items;
		}


		// The number of elements in the caller's span.
		std::size_t Size() const {
			return size;
		}


	private:
		ElementType* items;
		std::size_t size;
	};


	// The container's elements live in the span the caller gives. A vector over External is ready when the span holds Capacity
	// elements; it holds no elements before then, and it cannot grow.
	template <typename ElementType, std::size_t CapacityLimit>
	class ContainerStorage {
	public:
		static constexpr bool Growth = false;


		ContainerStorage() = default;


		explicit ContainerStorage(std::span<ElementType> memory)
			: items(memory.data())
			, size(memory.size()) {
		}


		bool Ready() const {
			return size >= CapacityLimit;
		}


		std::size_t Capacity() const {
			return CapacityLimit;
		}


		ElementType* Data() {
			return items;
		}


		const ElementType* Data() const {
			return items;
		}


		// A copy cannot conjure a buffer of its own: an External vector copies into the buffer it was given, and a copy of one is
		// not ready.
		ContainerStorage CopyFor(std::size_t) const {
			return ContainerStorage();
		}


		// The memory is the caller's span, so it cannot grow. The container refuses before it asks.
		bool Reserve(std::size_t) {
			return false;
		}


		// The storage has no allocator: a copy takes the storage of the source container.
		constexpr bool HasAllocator() const {
			return false;
		}


	private:
		ElementType* items = nullptr;
		std::size_t size = 0;
	};
};

}
