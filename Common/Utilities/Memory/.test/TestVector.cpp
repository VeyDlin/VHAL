#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/PoolAllocator.h>
#include <Utilities/Memory/Vector.h>
#include "SimAllocator.h"
#include "SimCheck.h"

namespace {

// A Vector grows and frees its buffer through the allocator it was given, and no other.
void VectorUsesOnlyItsAllocator() {
	static uint8_t buffer[2048];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> adapter(heap);
	SimRecordingAllocator recording(adapter);

	{
		Memory::Vector<int, 0, Memory::FromHeap<>> v(&recording);
		for (int i = 0; i < 40; i++) {
			SIM_CHECK(v.PushBack(i) == ResultStatus::ok);
		}
		SIM_CHECK(v.Size() == 40);
		SIM_CHECK(v[39] == 39);
		SIM_CHECK(recording.Allocations() == 0);
		SIM_CHECK(recording.Reallocations() >= 1);
	}

	SIM_CHECK(recording.Deallocations() == 1);
	SIM_CHECK(heap.UsedBytes() == 0);
}

// A Vector with no allocator cannot make a buffer. Every growing operation refuses and leaves the vector empty.
void VectorWithoutAllocatorRefuses() {
	Memory::Vector<int, 0, Memory::FromHeap<>> v;
	SIM_CHECK(v.PushBack(1) == ResultStatus::notReady);
	SIM_CHECK(v.EmplaceBack(2) == nullptr);
	SIM_CHECK(v.Reserve(4) == ResultStatus::notReady);
	SIM_CHECK(v.Resize(3) == ResultStatus::notReady);
	SIM_CHECK(v.Insert(0, 5) == ResultStatus::notReady);
	SIM_CHECK(v.Size() == 0);
	SIM_CHECK(v.Capacity() == 0);
	SIM_CHECK(!v.Ready());

	Memory::Vector<int, 0, Memory::FromHeap<>> copy(v);
	SIM_CHECK(copy.Empty());
	SIM_CHECK(copy.Assign(v) == ResultStatus::ok);

	Memory::Vector<int, 0, Memory::FromHeap<>> assigned;
	assigned = v;
	SIM_CHECK(assigned.Empty());
}

// Front, Back and At of a container that can be empty return a pointer, which is null when the container is empty or the index is
// past the end.
void VectorAccessorsOnEmptyReturnNull() {
	static uint8_t buffer[256];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> adapter(heap);

	Memory::Vector<int, 0, Memory::FromHeap<>> empty(&adapter);
	SIM_CHECK(empty.Front() == nullptr);
	SIM_CHECK(empty.Back() == nullptr);
	SIM_CHECK(empty.At(0) == nullptr);

	const Memory::Vector<int, 0, Memory::FromHeap<>>& constEmpty = empty;
	SIM_CHECK(constEmpty.Front() == nullptr);
	SIM_CHECK(constEmpty.Back() == nullptr);
	SIM_CHECK(constEmpty.At(0) == nullptr);

	Memory::Vector<int, 0, Memory::FromHeap<>> filled(&adapter);
	SIM_CHECK(filled.PushBack(1) == ResultStatus::ok);
	SIM_CHECK(filled.PushBack(2) == ResultStatus::ok);
	SIM_CHECK(*filled.Front() == 1);
	SIM_CHECK(*filled.Back() == 2);
	SIM_CHECK(filled.At(0) != nullptr);
	SIM_CHECK(*filled.At(1) == 2);
	SIM_CHECK(filled.At(2) == nullptr);
}

// A capacity whose byte count does not fit in size_t is refused. The vector keeps its elements and capacity.
void VectorRefusesCapacityThatOverflows() {
	static uint8_t buffer[2048];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> adapter(heap);
	Memory::Vector<int, 0, Memory::FromHeap<>> v(&adapter);
	SIM_CHECK(v.PushBack(5) == ResultStatus::ok);

	const std::size_t maxSize = std::numeric_limits<std::size_t>::max();
	SIM_CHECK(v.Reserve(maxSize / 4) != ResultStatus::ok);
	SIM_CHECK(v.Resize(maxSize / 2) != ResultStatus::ok);
	SIM_CHECK(v.Capacity() == 4);
	SIM_CHECK(v.Size() == 1);
	SIM_CHECK(v[0] == 5);
	SIM_CHECK(heap.UsedBytes() == 16);
}

// EmplaceBack and PushBack take an element of the vector itself. The push may grow the buffer, and the value must
// still be the one the element held before the growth.
void PushFromOwnElementAcrossGrowth() {
	static uint8_t buffer[2048];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> adapter(heap);
	Memory::Vector<int, 0, Memory::FromHeap<>> v(&adapter);
	for (int i = 1; i <= 4; i++) {
		SIM_CHECK(v.PushBack(i) == ResultStatus::ok);
	}

	int* added = v.EmplaceBack(v[0]);
	SIM_CHECK(added != nullptr);
	SIM_CHECK(v.Size() == 5);
	SIM_CHECK(*added == 1);

	for (int i = 0; i < 3; i++) {
		SIM_CHECK(v.PushBack(10 + i) == ResultStatus::ok);
	}
	SIM_CHECK(v.Size() == 8);
	SIM_CHECK(v.PushBack(std::move(v[1])) == ResultStatus::ok);
	SIM_CHECK(v.Size() == 9);
	SIM_CHECK(v[8] == 2);
}

// The default policy is Inside, and the default allocator type of FromHeap is IAllocator: a heap is not an IAllocator, so a
// Vector over a heap type calls it directly and the heap has no virtual table.
void VectorDefaultsToInsideAndIAllocator() {
	static_assert(std::is_same_v<Memory::Vector<int, 4>, Memory::Vector<int, 4, Memory::Inside>>);
	static_assert(std::is_same_v<Memory::FromHeap<>, Memory::FromHeap<Memory::IAllocator, true>>);
	static_assert(!std::is_base_of_v<Memory::IAllocator, Memory::Heap<>>);
	static_assert(!std::is_polymorphic_v<Memory::Heap<>>);
}

// A Vector over a heap type grows, copies and frees its buffer in that heap.
void VectorOverHeapTypeUsesTheHeap() {
	static uint8_t buffer[2048];
	Memory::Heap<> heap(buffer, sizeof(buffer));

	{
		Memory::Vector<int, 0, Memory::FromHeap<Memory::Heap<>>> v(&heap);
		for (int i = 0; i < 40; i++) {
			SIM_CHECK(v.PushBack(i) == ResultStatus::ok);
		}
		SIM_CHECK(v.Size() == 40);
		SIM_CHECK(v[39] == 39);
		SIM_CHECK(heap.UsedBytes() > 0);

		Memory::Vector<int, 0, Memory::FromHeap<Memory::Heap<>>> copy(v);
		SIM_CHECK(copy.Size() == 40);
		SIM_CHECK(copy[5] == 5);

		v.Erase(0);
		SIM_CHECK(v.Size() == 39);
		SIM_CHECK(v[0] == 1);
	}

	SIM_CHECK(heap.UsedBytes() == 0);
}

// A pool is an IAllocator, so it serves the default form, and it also serves the heap-type form.
void VectorOverPoolAllocatorType() {
	Memory::PoolAllocator<32, 2> pool;
	Memory::Vector<int, 0, Memory::FromHeap<Memory::PoolAllocator<32, 2>>> v(&pool);
	SIM_CHECK(v.PushBack(3) == ResultStatus::ok);
	SIM_CHECK(v.Size() == 1);
	SIM_CHECK(v[0] == 3);
}

// A static vector keeps its elements in the object, needs no heap, and refuses a push past its capacity with filled.
void VectorInsideIsStaticAndRefusesWhenFull() {
	Memory::Vector<int, 2> v;
	SIM_CHECK(v.Ready());
	SIM_CHECK(v.Capacity() == 2);
	SIM_CHECK(v.PushBack(1) == ResultStatus::ok);
	SIM_CHECK(v.PushBack(2) == ResultStatus::ok);
	SIM_CHECK(v.PushBack(3) == ResultStatus::filled);
	SIM_CHECK(v.Size() == 2);
	SIM_CHECK(*v.Back() == 2);
	SIM_CHECK(v.Reserve(3) == ResultStatus::filled);
	SIM_CHECK(v.Resize(3) == ResultStatus::filled);
	SIM_CHECK(v.Size() == 2);
}

}

int main() {
	VectorUsesOnlyItsAllocator();
	VectorWithoutAllocatorRefuses();
	VectorAccessorsOnEmptyReturnNull();
	VectorRefusesCapacityThatOverflows();
	PushFromOwnElementAcrossGrowth();
	VectorDefaultsToInsideAndIAllocator();
	VectorOverHeapTypeUsesTheHeap();
	VectorOverPoolAllocatorType();
	VectorInsideIsStaticAndRefusesWhenFull();
	return MemorySim::Finish("TestVector");
}
