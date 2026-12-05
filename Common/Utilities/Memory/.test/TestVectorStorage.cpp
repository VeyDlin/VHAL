#include <VhalCheck.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Vector.h>

#include "AllocatorDoubles.h"
#include "SimCheck.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>


// Host tests of the Vector storage policies. The same body runs over Inside, FromHeap and External. The FromHeap cases check that a
// heap defragmentation may move the block under the vector and that the elements survive it, that a FromHeap vector with no
// allocator refuses instead of crashing, and that the elements of every policy are aligned.


namespace {

using Heap = Memory::Heap<>;
using DefragHeap = Memory::Heap<Memory::IncrementalDefrag<8>>;


// The body of the three policy cases. Grows is whether the policy may hold more than Capacity elements.
template <typename Policy, bool Grows, typename Make>
void VectorPolicyBody(Make make) {
	Memory::Vector<int, 4, Policy> v = make();
	VHAL_CHECK(v.Ready());
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(0));
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(4));
	VHAL_CHECK(v.Empty());
	VHAL_CHECK(v.Front() == nullptr);
	VHAL_CHECK(v.Back() == nullptr);
	VHAL_CHECK(v.At(0) == nullptr);

	for (int i = 0; i < 4; i++) {
		VHAL_CHECK_EQ(v.PushBack(i), ResultStatus::ok);
	}
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(4));
	VHAL_CHECK_EQ(*v.Front(), 0);
	VHAL_CHECK_EQ(*v.Back(), 3);
	VHAL_CHECK(v.At(3) != nullptr);
	VHAL_CHECK_EQ(*v.At(3), 3);
	VHAL_CHECK(v.At(4) == nullptr);

	VHAL_CHECK_EQ(v.PushBack(4), Grows ? ResultStatus::ok : ResultStatus::filled);
	VHAL_CHECK_EQ(v.Size(), Grows ? static_cast<std::size_t>(5) : static_cast<std::size_t>(4));

	v.PopBack();
	VHAL_CHECK_EQ(v.Size(), Grows ? static_cast<std::size_t>(4) : static_cast<std::size_t>(3));
	VHAL_CHECK_EQ(*v.Back(), Grows ? 3 : 2);
	v.Erase(0);
	VHAL_CHECK_EQ(v.Size(), Grows ? static_cast<std::size_t>(3) : static_cast<std::size_t>(2));
	VHAL_CHECK_EQ(*v.Front(), 1);
}

}


void VectorInsideBody() {
	VectorPolicyBody<Memory::Inside, false>([] {
		return Memory::Vector<int, 4>();
	});
}


void VectorFromHeapBody() {
	MallocAllocator allocator;
	VectorPolicyBody<Memory::FromHeap<>, true>([&allocator] {
		return Memory::Vector<int, 4, Memory::FromHeap<>>(&allocator);
	});
}


void VectorExternalBody() {
	std::array<int, 4> memory = {};
	VectorPolicyBody<Memory::External, false>([&memory] {
		return Memory::Vector<int, 4, Memory::External>(std::span<int>(memory));
	});
}


// A defragmentation that moves the block of a FromHeap vector keeps its elements. The block is placed behind a large free block,
// so the first defragmentation step moves it down.
void VectorFromHeapSurvivesADefragMove() {
	std::uint8_t arena[512];
	DefragHeap heap(arena, sizeof(arena));
	Memory::AllocatorOf<DefragHeap> adapter(heap);

	Memory::Handle blocker = heap.Allocate(256);
	VHAL_CHECK(blocker.IsValid());

	Memory::Vector<int, 4, Memory::FromHeap<>> v(&adapter);
	for (int i = 1; i <= 4; i++) {
		VHAL_CHECK_EQ(v.PushBack(i), ResultStatus::ok);
	}

	const int* before = v.Data();
	VHAL_CHECK(before != nullptr);
	heap.Deallocate(blocker);
	heap.Defragment();

	const int* after = v.Data();
	VHAL_CHECK(after != nullptr);
	VHAL_CHECK(after != before);
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(4));
	for (int i = 0; i < 4; i++) {
		VHAL_CHECK_EQ(v[i], i + 1);
	}
	VHAL_CHECK_EQ(*v.Back(), 4);
}


// A FromHeap vector with no allocator has no memory. Every write refuses with notReady, every accessor is null, and the vector does
// not crash. This is the exit-139 case of the audit, which dereferenced the missing default heap.
void VectorFromHeapWithoutAllocatorRefuses() {
	Memory::Vector<int, 4, Memory::FromHeap<>> v;
	VHAL_CHECK(!v.Ready());
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(0));
	VHAL_CHECK_EQ(v.PushBack(1), ResultStatus::notReady);
	VHAL_CHECK(v.EmplaceBack(2) == nullptr);
	VHAL_CHECK_EQ(v.Reserve(8), ResultStatus::notReady);
	VHAL_CHECK_EQ(v.Resize(4), ResultStatus::notReady);
	VHAL_CHECK_EQ(v.Insert(0, 3), ResultStatus::notReady);
	VHAL_CHECK(v.Front() == nullptr);
	VHAL_CHECK(v.Back() == nullptr);
	VHAL_CHECK(v.At(0) == nullptr);
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(0));

	// A copy of the empty vector with no allocator is empty as well.
	Memory::Vector<int, 4, Memory::FromHeap<>> copy(v);
	VHAL_CHECK(copy.Empty());
}


// An allocator whose block is not aligned for the element leaves the storage not ready, and the vector refuses every write.
namespace {

class MisalignedAllocator : public Memory::IAllocator {
public:
	Memory::Handle Allocate(std::size_t size) override {
		Memory::Entry* entry = new Memory::Entry;
		entry->Activate(static_cast<std::uint8_t*>(std::malloc(size + 1)) + 1, size);
		return Memory::Handle(entry);
	}


	void Deallocate(Memory::Handle& handle) override {
		if (!handle.IsValid()) {
			return;
		}

		Memory::Entry* entry = handle.GetEntry();
		std::free(static_cast<std::uint8_t*>(entry->data) - 1);
		handle.Invalidate();
		delete entry;
	}


	Memory::Handle Reallocate(Memory::Handle&, std::size_t) override {
		return Memory::Handle();
	}
};

}


void VectorFromHeapWithMisalignedBlockRefuses() {
	MisalignedAllocator allocator;
	Memory::Vector<int, 4, Memory::FromHeap<>> v(&allocator);
	VHAL_CHECK(!v.Ready());
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(0));
	VHAL_CHECK_EQ(v.PushBack(1), ResultStatus::notReady);
	VHAL_CHECK(v.Data() == nullptr);
}


// The growth is an option of FromHeap: with Grow false the block is a heap block that never grows, and a push past Capacity
// refuses with filled.
void VectorFromHeapWithoutGrowthRefusesWhenFull() {
	MallocAllocator allocator;
	Memory::Vector<int, 4, Memory::FromHeap<Memory::IAllocator, false>> v(&allocator);
	for (int i = 0; i < 4; i++) {
		VHAL_CHECK_EQ(v.PushBack(i), ResultStatus::ok);
	}
	VHAL_CHECK_EQ(v.PushBack(4), ResultStatus::filled);
	VHAL_CHECK_EQ(v.Reserve(5), ResultStatus::filled);
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(4));
}


// An External vector is ready only when the span holds Capacity elements.
void VectorExternalTooSmallRefuses() {
	std::array<int, 3> memory = {};
	Memory::Vector<int, 4, Memory::External> v{std::span<int>(memory)};
	VHAL_CHECK(!v.Ready());
	VHAL_CHECK_EQ(v.PushBack(1), ResultStatus::notReady);
	VHAL_CHECK(v.Front() == nullptr);
	VHAL_CHECK(v.At(0) == nullptr);
}


namespace {

// A type whose alignment is 8 bytes, the alignment the heap gives the data of a movable block.
struct alignas(8) Eight {
	std::uint64_t value;
};

}


template <std::size_t Capacity>
void VectorElementAlignment() {
	using Element = Eight;

	Memory::Vector<Element, Capacity> inside;
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(inside.Data()) % alignof(Element) == 0);
	VHAL_CHECK_EQ(inside.PushBack(Element{7}), ResultStatus::ok);
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(inside.At(0)) % alignof(Element) == 0);

	alignas(8) std::array<Element, Capacity> memory = {};
	Memory::Vector<Element, Capacity, Memory::External> external{std::span<Element>(memory)};
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(external.Data()) % alignof(Element) == 0);
	VHAL_CHECK_EQ(external.PushBack(Element{8}), ResultStatus::ok);
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(external.At(0)) % alignof(Element) == 0);

	std::uint8_t arena[256];
	Memory::Heap<> heap(arena, sizeof(arena));
	Memory::Vector<Element, Capacity, Memory::FromHeap<Memory::Heap<>>> fromHeap(&heap);
	VHAL_CHECK(fromHeap.Ready());
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(fromHeap.Data()) % alignof(Element) == 0);
	VHAL_CHECK_EQ(fromHeap.PushBack(Element{9}), ResultStatus::ok);
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(fromHeap.At(0)) % alignof(Element) == 0);
	VHAL_CHECK(reinterpret_cast<std::uintptr_t>(fromHeap.At(fromHeap.Size() - 1)) % alignof(Element) == 0);
}


int main() {
	VectorInsideBody();
	VectorFromHeapBody();
	VectorExternalBody();
	VectorFromHeapSurvivesADefragMove();
	VectorFromHeapWithoutAllocatorRefuses();
	VectorFromHeapWithMisalignedBlockRefuses();
	VectorFromHeapWithoutGrowthRefusesWhenFull();
	VectorExternalTooSmallRefuses();
	VectorElementAlignment<1>();
	VectorElementAlignment<3>();
	VectorElementAlignment<7>();

	return VhalCheck::Finish("TestVectorStorage");
}
