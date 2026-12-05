#include <VhalCheck.h>
#include <Utilities/Memory/Heap.h>
#include <Utilities/Memory/Vector.h>

#include "AllocatorDoubles.h"
#include "SimCheck.h"

#include <cstddef>
#include <cstdint>


// Host tests of a vector whose allocator refuses memory: each growing operation reports the refusal, and the vector keeps its
// elements and capacity. The refusing allocator is RefusingAllocator, over a heap of a fixed buffer.


namespace {

using HeapVector = Memory::Vector<int, 0, Memory::FromHeap<>>;

// Four elements in a vector of capacity four: the next growing operation needs an allocation.
void FillFour(HeapVector& v) {
	for (int i = 1; i <= 4; ++i) {
		v.PushBack(i);
	}
}


bool HoldsOneToFour(const HeapVector& v) {
	if (v.Size() != 4) {
		return false;
	}
	for (std::size_t i = 0; i < 4; ++i) {
		if (v[i] != static_cast<int>(i + 1)) {
			return false;
		}
	}
	return true;
}


// Counts the live objects of its type, so a test can see when the vector constructs and destroys them.
struct Live {
	static inline int count = 0;
	int value;

	explicit Live(int v) : value(v) {
		++count;
	}

	Live(const Live& other) : value(other.value) {
		++count;
	}

	Live(Live&& other) noexcept : value(other.value) {
		++count;
	}

	~Live() {
		--count;
	}
};

}


void VectorPushBackWhenGrowFailsKeepsContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector v(&alloc);
	FillFour(v);
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(4));

	alloc.refusing = true;
	VHAL_CHECK_EQ(v.PushBack(5), ResultStatus::outOfMemory);

	VHAL_CHECK(HoldsOneToFour(v));
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(4));

	alloc.refusing = false;
	VHAL_CHECK_EQ(v.PushBack(5), ResultStatus::ok);
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(5));
	VHAL_CHECK_EQ(v[4], 5);
}


void VectorPushBackCopyWhenGrowFailsKeepsContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector v(&alloc);
	FillFour(v);

	alloc.refusing = true;
	const int value = 5;
	v.PushBack(value);

	VHAL_CHECK(HoldsOneToFour(v));
}


void VectorEmplaceBackWhenGrowFailsKeepsContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector v(&alloc);
	FillFour(v);

	alloc.refusing = true;
	v.EmplaceBack(5);

	VHAL_CHECK(HoldsOneToFour(v));
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(4));
}


void VectorEmplaceBackWhenGrowFailsConstructsNothing() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	Memory::Vector<Live, 0, Memory::FromHeap<>> v(&alloc);
	for (int i = 1; i <= 4; ++i) {
		v.PushBack(Live(i));
	}
	VHAL_CHECK_EQ(Live::count, 4);

	alloc.refusing = true;
	v.EmplaceBack(7);

	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(4));
	VHAL_CHECK_EQ(Live::count, 4);
}


void VectorInsertWhenGrowFailsKeepsContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector v(&alloc);
	FillFour(v);

	alloc.refusing = true;
	VHAL_CHECK_EQ(v.Insert(0, 9), ResultStatus::outOfMemory);

	VHAL_CHECK(HoldsOneToFour(v));
}


void VectorReserveWhenAllocationFailsKeepsContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector v(&alloc);
	FillFour(v);

	alloc.refusing = true;
	VHAL_CHECK_EQ(v.Reserve(100), ResultStatus::outOfMemory);

	VHAL_CHECK(HoldsOneToFour(v));
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(4));
}


void VectorResizeUpWhenAllocationFailsKeepsContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector v(&alloc);
	FillFour(v);

	alloc.refusing = true;
	VHAL_CHECK_EQ(v.Resize(10), ResultStatus::outOfMemory);

	VHAL_CHECK(HoldsOneToFour(v));
	VHAL_CHECK_EQ(v.Capacity(), static_cast<std::size_t>(4));
}


void VectorPushAfterFailedGrowRecovers() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	Memory::Vector<char, 0, Memory::FromHeap<>> v(&alloc);
	v.PushBack('a');
	v.PushBack('b');
	v.PushBack('c');
	v.PushBack('d');

	alloc.refusing = true;
	v.PushBack('e');
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(4));

	alloc.refusing = false;
	v.PushBack('e');
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(5));
	VHAL_CHECK_EQ(v[4], 'e');
}


void VectorGrowingOperationsReportSuccessAndFailure() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector v(&alloc);
	VHAL_CHECK_EQ(v.PushBack(1), ResultStatus::ok);
	VHAL_CHECK_EQ(v.PushBack(2), ResultStatus::ok);
	VHAL_CHECK_EQ(v.PushBack(3), ResultStatus::ok);
	VHAL_CHECK_EQ(v.PushBack(4), ResultStatus::ok);

	alloc.refusing = true;
	VHAL_CHECK_EQ(v.PushBack(5), ResultStatus::outOfMemory);
	VHAL_CHECK(v.EmplaceBack(5) == nullptr);
	VHAL_CHECK_EQ(v.Insert(0, 9), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(v.Reserve(100), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(v.Resize(100), ResultStatus::outOfMemory);
	VHAL_CHECK_EQ(v.Reserve(v.Capacity()), ResultStatus::ok);
	VHAL_CHECK_EQ(v.Resize(v.Size()), ResultStatus::ok);
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(4));

	alloc.refusing = false;
	VHAL_CHECK(v.EmplaceBack(5) != nullptr);
	VHAL_CHECK_EQ(v.Reserve(100), ResultStatus::ok);
	VHAL_CHECK_EQ(v.Resize(7), ResultStatus::ok);
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(7));
}


void VectorCopyAssignWhenAllocationFailsKeepsOldContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector source(&alloc);
	// Five elements in a buffer of eight: the target, with a buffer of four, needs a larger one to hold them.
	FillFour(source);
	VHAL_CHECK_EQ(source.PushBack(5), ResultStatus::ok);
	HeapVector target(&alloc);
	target.PushBack(7);
	target.PushBack(8);

	alloc.refusing = true;
	target = source;

	VHAL_CHECK_EQ(target.Size(), static_cast<std::size_t>(2));
	VHAL_CHECK_EQ(target[0], 7);
	VHAL_CHECK_EQ(target[1], 8);
}


void VectorCopyConstructWhenAllocationFailsYieldsEmpty() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector source(&alloc);
	FillFour(source);

	alloc.refusing = true;
	HeapVector copy(source);

	VHAL_CHECK_EQ(copy.Size(), static_cast<std::size_t>(0));
	VHAL_CHECK_EQ(copy.Capacity(), static_cast<std::size_t>(0));
	VHAL_CHECK(HoldsOneToFour(source));
}


void VectorAssignCopiesAndReportsSuccess() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector source(&alloc);
	FillFour(source);
	HeapVector target;

	VHAL_CHECK_EQ(target.Assign(source), ResultStatus::ok);
	VHAL_CHECK(HoldsOneToFour(target));
	VHAL_CHECK(HoldsOneToFour(source));
	VHAL_CHECK_EQ(target.Assign(target), ResultStatus::ok);
	VHAL_CHECK(HoldsOneToFour(target));
}


void VectorAssignWhenAllocationFailsReportsFalseAndKeepsContents() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector source(&alloc);
	// Five elements in a buffer of eight: the target, with a buffer of four, needs a larger one to hold them.
	FillFour(source);
	VHAL_CHECK_EQ(source.PushBack(5), ResultStatus::ok);
	HeapVector target(&alloc);
	target.PushBack(7);

	alloc.refusing = true;
	VHAL_CHECK_EQ(target.Assign(source), ResultStatus::outOfMemory);

	VHAL_CHECK_EQ(target.Size(), static_cast<std::size_t>(1));
	VHAL_CHECK_EQ(target[0], 7);
	VHAL_CHECK_EQ(target.Capacity(), static_cast<std::size_t>(4));
}


void VectorAssignEmptySourceEmptiesTarget() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	HeapVector target(&alloc);
	target.PushBack(1);
	HeapVector empty(&alloc);

	alloc.refusing = true;
	// Nothing to allocate for an empty source, so even a refusing allocator succeeds.
	VHAL_CHECK_EQ(target.Assign(empty), ResultStatus::ok);
	VHAL_CHECK_EQ(target.Size(), static_cast<std::size_t>(0));
}


void VectorAssignDestroysOldElementsExactlyOnce() {
	std::uint8_t buffer[4096];
	Memory::Heap<> heap(buffer, sizeof(buffer));
	Memory::AllocatorOf<Memory::Heap<>> inner(heap);
	RefusingAllocator alloc(inner);
	Memory::Vector<Live, 0, Memory::FromHeap<>> source(&alloc);
	for (int i = 1; i <= 3; ++i) {
		source.PushBack(Live(i));
	}
	Memory::Vector<Live, 0, Memory::FromHeap<>> target(&alloc);
	for (int i = 10; i <= 11; ++i) {
		target.PushBack(Live(i));
	}
	VHAL_CHECK_EQ(Live::count, 5);

	VHAL_CHECK_EQ(target.Assign(source), ResultStatus::ok);
	VHAL_CHECK_EQ(target.Size(), static_cast<std::size_t>(3));
	VHAL_CHECK_EQ(Live::count, 6);
}


// Insert past the end is refused, and an insert at the end is not.
void VectorInsertPastEndReportsOutOfRange() {
	MallocAllocator heap;
	HeapVector v(&heap);
	VHAL_CHECK_EQ(v.PushBack(1), ResultStatus::ok);
	VHAL_CHECK_EQ(v.Insert(2, 9), ResultStatus::outOfRange);
	VHAL_CHECK_EQ(v.Insert(1, 2), ResultStatus::ok);
	VHAL_CHECK_EQ(v.Size(), static_cast<std::size_t>(2));
}


int main() {
	VectorPushBackWhenGrowFailsKeepsContents();
	VectorPushBackCopyWhenGrowFailsKeepsContents();
	VectorEmplaceBackWhenGrowFailsKeepsContents();
	VectorEmplaceBackWhenGrowFailsConstructsNothing();
	VectorInsertWhenGrowFailsKeepsContents();
	VectorReserveWhenAllocationFailsKeepsContents();
	VectorResizeUpWhenAllocationFailsKeepsContents();
	VectorPushAfterFailedGrowRecovers();
	VectorGrowingOperationsReportSuccessAndFailure();
	VectorCopyAssignWhenAllocationFailsKeepsOldContents();
	VectorCopyConstructWhenAllocationFailsYieldsEmpty();
	VectorAssignCopiesAndReportsSuccess();
	VectorAssignWhenAllocationFailsReportsFalseAndKeepsContents();
	VectorAssignEmptySourceEmptiesTarget();
	VectorAssignDestroysOldElementsExactlyOnce();
	VectorInsertPastEndReportsOutOfRange();

	return VhalCheck::Finish("TestVectorRefusal");
}
