#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include "FakeMemory.h"
#include <cstdio>


// Host tests of the bump allocator: the next free address of a usable range, the refusal at the range end, and the checks that
// keep the range inside the memory. Each check names the defect it covers.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestBumpAllocator.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define ALLOC_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// The addresses run from the range start to the range end, with no gap. The last record ends exactly at the end, and an empty
// allocation there is accepted. One byte more is refused.
void TestAllocateToRangeEnd() {
	FakeMemory memory;
	RandomAccess::BumpAllocator allocator(memory, MemoryRange{ 8, 24 });

	Result<uint32> first = allocator.Allocate(4);
	ALLOC_EQ(first.IsOk(), 1);
	ALLOC_EQ(first.Value(), 8);

	ALLOC_EQ(allocator.Allocate(4).Value(), 12);
	ALLOC_EQ(allocator.Allocate(4).Value(), 16);
	ALLOC_EQ(allocator.Allocate(4).Value(), 20);

	Result<uint32> atEnd = allocator.Allocate(0);
	ALLOC_EQ(atEnd.IsOk(), 1);
	ALLOC_EQ(atEnd.Value(), 24);

	ALLOC_EQ(allocator.Allocate(1).Error(), ResultStatus::outOfRange);
}


// A refused allocation consumes nothing: the size that fits after it still gets the old next address.
void TestRefusedAllocationKeepsPosition() {
	FakeMemory memory;
	RandomAccess::BumpAllocator allocator(memory, MemoryRange{ 0, 8 });

	ALLOC_EQ(allocator.Allocate(9).Error(), ResultStatus::outOfRange);

	Result<uint32> whole = allocator.Allocate(8);
	ALLOC_EQ(whole.IsOk(), 1);
	ALLOC_EQ(whole.Value(), 0);

	Result<uint32> atEnd = allocator.Allocate(0);
	ALLOC_EQ(atEnd.IsOk(), 1);
	ALLOC_EQ(atEnd.Value(), 8);
}


// A range that leaves the memory, or starts after its end, is refused before any address is handed out.
void TestRangeIsChecked() {
	FakeMemory memory;

	RandomAccess::BumpAllocator beyond(memory, MemoryRange{ 0, 65 });
	ALLOC_EQ(beyond.Allocate(0).Error(), ResultStatus::outOfRange);

	RandomAccess::BumpAllocator inverted(memory, MemoryRange{ 16, 8 });
	ALLOC_EQ(inverted.Allocate(0).Error(), ResultStatus::outOfRange);

	RandomAccess::BumpAllocator empty(memory, MemoryRange{ 64, 64 });
	Result<uint32> atEnd = empty.Allocate(0);
	ALLOC_EQ(atEnd.IsOk(), 1);
	ALLOC_EQ(atEnd.Value(), 64);
	ALLOC_EQ(empty.Allocate(1).Error(), ResultStatus::outOfRange);
}


// The allocator hands out addresses, and the memory at those addresses is the one the caller gave: the two are the same object,
// and a byte written through one is read through the other.
void TestAllocatedAddressIsInTheMemory() {
	FakeMemory memory;
	RandomAccess::BumpAllocator allocator(memory, MemoryRange{ 8, 12 });

	Result<uint32> address = allocator.Allocate(1);
	ALLOC_EQ(address.Value(), 8);

	uint8 value = 0x5A;
	ALLOC_EQ(allocator.GetMemory().Write(address.Value(), std::span<const uint8>(&value, 1)), ResultStatus::ok);

	uint8 read = 0;
	ALLOC_EQ(memory.Read(address.Value(), std::span<uint8>(&read, 1)), ResultStatus::ok);
	ALLOC_EQ(read, 0x5A);
}


} // namespace


int main() {
	TestAllocateToRangeEnd();
	TestRefusedAllocationKeepsPosition();
	TestRangeIsChecked();
	TestAllocatedAddressIsInTheMemory();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestBumpAllocator: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestBumpAllocator: all checks passed\n");
	return 0;
}
