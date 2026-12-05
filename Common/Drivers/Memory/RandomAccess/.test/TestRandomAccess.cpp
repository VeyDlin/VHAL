#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
#include <cstddef>
#include <cstdio>
#include <span>


// Host tests of the memory contracts: the shared read range check. The check is protected, so a test reaches it through a
// derived class that only forwards to it. Each check names the defect it covers.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRandomAccess.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RAM_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


// Forwards to the protected check of the contract, so the tests can call it.
struct RangeChecker : public IRandomAccessMemory {
	uint64 capacity = 0;


	uint64 GetCapacity() const override {
		return capacity;
	}


	ResultStatus Read(uint64 address, std::span<uint8> data) override {
		return CheckRange(capacity, address, data.size());
	}


	ResultStatus Write(uint64 address, std::span<const uint8> data) override {
		return CheckRange(capacity, address, data.size());
	}


	static ResultStatus Check(uint64 capacity, uint64 address, std::size_t size) {
		return CheckRange(capacity, address, size);
	}
};


// A range inside the memory is accepted, and one that ends exactly at the capacity is accepted too.
void TestRangeInside() {
	RAM_EQ(RangeChecker::Check(16u * 1024u * 1024u, 0, 256), ResultStatus::ok);
	RAM_EQ(RangeChecker::Check(16u * 1024u * 1024u, 0xFFF000u, 4096), ResultStatus::ok);
}


// One byte past the end is outOfRange, so a range that crosses the capacity is never accepted.
void TestRangePastEnd() {
	RAM_EQ(RangeChecker::Check(16u * 1024u * 1024u, 0xFFF000u, 4097), ResultStatus::outOfRange);
	RAM_EQ(RangeChecker::Check(16u * 1024u * 1024u, 0xFFFFFFu, 2), ResultStatus::outOfRange);
}


// A start at the capacity is accepted for an empty range and refused for one byte. A start past the capacity is refused.
void TestStartAtAndPastCapacity() {
	RAM_EQ(RangeChecker::Check(16u * 1024u * 1024u, 0x1000000u, 0), ResultStatus::ok);
	RAM_EQ(RangeChecker::Check(16u * 1024u * 1024u, 0x1000000u, 1), ResultStatus::outOfRange);
	RAM_EQ(RangeChecker::Check(16u * 1024u * 1024u, 0x1000001u, 0), ResultStatus::outOfRange);
}


// The comparison is in 64 bits. In a memory of 2^33 bytes, a range from address 2^32 - 1 has room for 2^32 + 1 bytes: that many
// end exactly at the capacity, and one more is outside. A 32-bit sum would wrap the end and accept it.
void TestSixtyFourBitCompare() {
	uint64 fourGiB = static_cast<uint64>(1) << 32;
	uint64 capacity = static_cast<uint64>(1) << 33;
	RAM_EQ(RangeChecker::Check(capacity, 0xFFFFFFFFu, static_cast<std::size_t>(fourGiB + 1)), ResultStatus::ok);
	RAM_EQ(RangeChecker::Check(capacity, 0xFFFFFFFFu, static_cast<std::size_t>(fourGiB + 2)), ResultStatus::outOfRange);
}


// A zero-capacity memory accepts only the empty range at address 0.
void TestZeroCapacity() {
	RAM_EQ(RangeChecker::Check(0, 0, 0), ResultStatus::ok);
	RAM_EQ(RangeChecker::Check(0, 0, 1), ResultStatus::outOfRange);
	RAM_EQ(RangeChecker::Check(0, 1, 0), ResultStatus::outOfRange);
}


} // namespace


int main() {
	TestRangeInside();
	TestRangePastEnd();
	TestStartAtAndPastCapacity();
	TestSixtyFourBitCompare();
	TestZeroCapacity();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRandomAccess: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRandomAccess: all checks passed\n");
	return 0;
}
