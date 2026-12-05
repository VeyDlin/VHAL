#include <Drivers/Memory/RandomAccess/Record.h>
#include "FakeMemory.h"
#include <cstdio>
#include <cstring>
#include <type_traits>


// Host tests of Record<T> over the random-access contract: a record bound to an address, its typed read and write, its comparisons,
// and the compile-time rules that keep a bus error visible. The record over a chip is checked in the modules that have a chip model
// (EEPROM and PSRAM), with the same body in RecordTests.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRecord.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRecord.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define RECORD_EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define RECORD_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


using RecordU32 = RandomAccess::Record<uint32>;


template<typename T>
concept CanPostIncrement = requires(T record) { record++; };

template<typename T>
concept CanPreIncrement = requires(T record) { ++record; };

template<typename T>
concept CanPostDecrement = requires(T record) { record--; };

template<typename T>
concept CanPreDecrement = requires(T record) { --record; };


// The compile-time rules of Record<T>: no conversion to the value or to a Result, no assignment from the value, and no increment or
// decrement. Each one would hide a bus error or make a read-modify-write look atomic.
static_assert(!std::is_convertible_v<RecordU32, uint32>, "Record<T> must not convert to T");
static_assert(!std::is_assignable_v<RecordU32&, uint32>, "Record<T> must not assign a value");
static_assert(!CanPostIncrement<RecordU32>, "Record<T> must not have a post-increment");
static_assert(!CanPreIncrement<RecordU32>, "Record<T> must not have a pre-increment");
static_assert(!CanPostDecrement<RecordU32>, "Record<T> must not have a post-decrement");
static_assert(!CanPreDecrement<RecordU32>, "Record<T> must not have a pre-decrement");


// A default record is not placed in any memory: every call returns noInit, and nothing reaches the memory.
void TestDefaultRecordIsNotPlaced() {
	RecordU32 blank;

	RECORD_EQ(blank.GetAllocation(), ResultStatus::noInit);
	RECORD_EQ(blank.GetAddress().Error(), ResultStatus::noInit);
	RECORD_EQ(RecordU32::dataSize, 4);

	Result<uint32> read = blank.Get();
	RECORD_EXPECT(read.IsErr());
	RECORD_EQ(read.Error(), ResultStatus::noInit);
	RECORD_EQ(blank.Set(1), ResultStatus::noInit);
}


// A record bound to an address reads and writes that address, through the contract. The bytes of the value go to the memory as
// they are, and the comparison reads them back.
void TestBoundRecord() {
	FakeMemory memory;
	RecordU32 record(memory, 8);

	RECORD_EQ(record.GetAllocation(), ResultStatus::ok);
	RECORD_EQ(record.GetAddress().Value(), 8);

	uint32 value = 0x11223344u;
	RECORD_EQ(record.Set(value), ResultStatus::ok);
	RECORD_EQ(memory.writeCalls, 1);

	uint32 raw = 0;
	std::memcpy(&raw, memory.bytes + 8, sizeof(raw));
	RECORD_EQ(raw, value);

	Result<uint32> loaded = record.Get();
	RECORD_EXPECT(loaded.IsOk());
	RECORD_EQ(loaded.Value(), value);

	RECORD_EQ(memory.readCalls, 1);
}


// Every comparison goes through the contract: a true and a false case for each operator.
void TestComparisons() {
	FakeMemory memory;
	RecordU32 record(memory, 0);

	RECORD_EQ(record.Set(5), ResultStatus::ok);

	Result<bool> equal = record == 5;
	RECORD_EXPECT(equal.IsOk() && equal.Value());
	Result<bool> notEqual = record != 5;
	RECORD_EXPECT(notEqual.IsOk() && !notEqual.Value());

	Result<bool> less = record < 10;
	RECORD_EXPECT(less.IsOk() && less.Value());
	Result<bool> notLess = record < 5;
	RECORD_EXPECT(notLess.IsOk() && !notLess.Value());

	Result<bool> greater = record > 1;
	RECORD_EXPECT(greater.IsOk() && greater.Value());
	Result<bool> notGreater = record > 5;
	RECORD_EXPECT(notGreater.IsOk() && !notGreater.Value());
}


// A record bound outside the memory is not read or written there: the memory's range check reaches the caller as an error.
void TestBoundRecordOutsideMemory() {
	FakeMemory memory;
	RecordU32 record(memory, FakeMemory::capacityBytes - 1);

	RECORD_EQ(record.GetAllocation(), ResultStatus::ok);

	Result<uint32> read = record.Get();
	RECORD_EXPECT(read.IsErr());
	RECORD_EQ(read.Error(), ResultStatus::outOfRange);

	RECORD_EQ(record.Set(1), ResultStatus::outOfRange);
	RECORD_EQ(memory.writeCalls, 0);
}


} // namespace


int main() {
	TestDefaultRecordIsNotPlaced();
	TestBoundRecord();
	TestComparisons();
	TestBoundRecordOutsideMemory();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRecord: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRecord: all checks passed\n");
	return 0;
}
