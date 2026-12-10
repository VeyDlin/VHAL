#include <Drivers/Memory/RandomAccess/MappedMemory.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <cstdio>
#include <span>


// Host tests of the view over a caller's span: the read and write at the start, the middle and the end, the range refusals, and the
// empty span. Each check names the defect it covers.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestMappedMemory.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define MAPPED_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// The size of the span the checks cover. Each check starts from a cleared or a filled array, so a byte a check did not write is visible.
constexpr std::size_t storageBytes = 64;


// A write at the start, the middle and the end lands in the span, and a read of each returns the bytes written.
void TestReadWriteStartMiddleEnd() {
	std::array<uint8, storageBytes> storage{};
	MappedMemory memory(storage);

	std::array<uint8, 4> head{ 0x11, 0x12, 0x13, 0x14 };
	std::array<uint8, 4> middle{ 0x21, 0x22, 0x23, 0x24 };
	std::array<uint8, 4> tail{ 0x31, 0x32, 0x33, 0x34 };

	MAPPED_EQ(memory.Write(0, head), ResultStatus::ok);
	MAPPED_EQ(memory.Write(30, middle), ResultStatus::ok);
	MAPPED_EQ(memory.Write(60, tail), ResultStatus::ok);

	MAPPED_EQ(storage[0], 0x11);
	MAPPED_EQ(storage[3], 0x14);
	MAPPED_EQ(storage[30], 0x21);
	MAPPED_EQ(storage[33], 0x24);
	MAPPED_EQ(storage[60], 0x31);
	MAPPED_EQ(storage[63], 0x34);

	std::array<uint8, 4> readBack{};
	MAPPED_EQ(memory.Read(0, readBack), ResultStatus::ok);
	MAPPED_EQ(readBack[0], 0x11);
	MAPPED_EQ(readBack[3], 0x14);

	MAPPED_EQ(memory.Read(30, readBack), ResultStatus::ok);
	MAPPED_EQ(readBack[0], 0x21);
	MAPPED_EQ(readBack[3], 0x24);

	MAPPED_EQ(memory.Read(60, readBack), ResultStatus::ok);
	MAPPED_EQ(readBack[0], 0x31);
	MAPPED_EQ(readBack[3], 0x34);
}


// A write touches only its own bytes: the neighbours of the written range keep their value.
void TestWriteLeavesNeighbours() {
	std::array<uint8, storageBytes> storage{};
	storage.fill(0xAA);
	MappedMemory memory(storage);

	std::array<uint8, 2> payload{ 0x01, 0x02 };
	MAPPED_EQ(memory.Write(10, payload), ResultStatus::ok);

	MAPPED_EQ(storage[9], 0xAA);
	MAPPED_EQ(storage[10], 0x01);
	MAPPED_EQ(storage[11], 0x02);
	MAPPED_EQ(storage[12], 0xAA);
}


// A range that starts inside and runs past the end is outOfRange, and nothing is written or read.
void TestRangePastEnd() {
	std::array<uint8, storageBytes> storage{};
	MappedMemory memory(storage);

	std::array<uint8, 4> payload{ 0x41, 0x42, 0x43, 0x44 };
	MAPPED_EQ(memory.Write(61, payload), ResultStatus::outOfRange);
	MAPPED_EQ(storage[61], 0);

	std::array<uint8, 4> readBack{ 0x55, 0x55, 0x55, 0x55 };
	MAPPED_EQ(memory.Read(61, readBack), ResultStatus::outOfRange);
	MAPPED_EQ(readBack[0], 0x55);
}


// A start past the capacity is outOfRange, even for an empty request, and so is a far address.
void TestStartPastCapacity() {
	std::array<uint8, storageBytes> storage{};
	MappedMemory memory(storage);

	std::array<uint8, 1> one{ 0 };
	MAPPED_EQ(memory.Read(65, one), ResultStatus::outOfRange);
	MAPPED_EQ(memory.Write(65, one), ResultStatus::outOfRange);
	MAPPED_EQ(memory.Read(0xFFFFFFFFu, one), ResultStatus::outOfRange);
	MAPPED_EQ(memory.Read(65, std::span<uint8>{}), ResultStatus::outOfRange);
}


// The address and the length are 32-bit in the contract. With a capacity of 0xFFFFFFFF, a start of 0xFFFFFFF0 and a length of 0x20
// would wrap past 0xFFFFFFFF; the check refuses them. Every request here is refused by the check, so the four-byte array behind the
// oversized span is never read.
void TestOverflowingRange() {
	std::array<uint8, 4> small{};
	std::span<uint8> huge(small.data(), 0xFFFFFFFFu);
	MappedMemory memory(huge);

	std::array<uint8, 0x20> longPayload{};
	MAPPED_EQ(memory.GetCapacity(), 0xFFFFFFFFu);
	MAPPED_EQ(memory.Write(0xFFFFFFF0u, longPayload), ResultStatus::outOfRange);
	MAPPED_EQ(memory.Read(0xFFFFFFF0u, longPayload), ResultStatus::outOfRange);
	MAPPED_EQ(memory.Read(0xFFFFFFFFu, std::span<uint8>(longPayload.data(), 1)), ResultStatus::outOfRange);
}


// An empty span has no capacity: an empty request at address 0 is ok, and any byte is outOfRange.
void TestEmptySpan() {
	std::span<uint8> none;
	MappedMemory memory(none);

	std::array<uint8, 1> one{ 0 };
	MAPPED_EQ(memory.GetCapacity(), 0);
	MAPPED_EQ(memory.Read(0, std::span<uint8>{}), ResultStatus::ok);
	MAPPED_EQ(memory.Write(0, std::span<const uint8>{}), ResultStatus::ok);
	MAPPED_EQ(memory.Read(0, one), ResultStatus::outOfRange);
	MAPPED_EQ(memory.Write(0, one), ResultStatus::outOfRange);
	MAPPED_EQ(memory.Read(1, std::span<uint8>{}), ResultStatus::outOfRange);
}


// An empty request at the capacity is ok, so a caller can end a transfer exactly at the last byte.
void TestEmptyAtCapacity() {
	std::array<uint8, storageBytes> storage{};
	MappedMemory memory(storage);

	MAPPED_EQ(memory.Read(64, std::span<uint8>{}), ResultStatus::ok);
	MAPPED_EQ(memory.Write(64, std::span<const uint8>{}), ResultStatus::ok);
}


} // namespace


int main() {
	TestReadWriteStartMiddleEnd();
	TestWriteLeavesNeighbours();
	TestRangePastEnd();
	TestStartPastCapacity();
	TestOverflowingRange();
	TestEmptySpan();
	TestEmptyAtCapacity();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestMappedMemory: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestMappedMemory: all checks passed\n");
	return 0;
}
