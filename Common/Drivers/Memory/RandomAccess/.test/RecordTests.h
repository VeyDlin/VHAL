#pragma once
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstdio>
#include <cstring>
#include <span>


// The same checks of Record<T> over every random-access memory: a record is placed in a usable range, written and read back through
// the memory contract, compared with every operator, and allocated up to the range end, where the next record is refused. The bytes
// just outside the range are written before the records and read after them, so a record that leaves the range shows. A module with
// a chip model calls this with its driver; the checks are the same, so the wrapper is shown to be common to the implementations.
//
// The range is a whole number of uint32 records. Returns the number of failed checks, and the caller adds it to its own count.
template<typename Memory>
int RunRecordTests(Memory &memory, MemoryRange range) {
	int failures = 0;

	auto expect = [&failures](bool condition, const char* expression, int line) {
		if (!condition) {
			failures++;
			std::fprintf(stderr, "RecordTests.h:%d: check failed: %s\n", line, expression);
		}
	};

	auto equal = [&failures](long long actual, long long expected, const char* expression, int line) {
		if (actual != expected) {
			failures++;
			std::fprintf(stderr, "RecordTests.h:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
		}
	};

	equal(static_cast<long long>(range.end - range.start) % 4, 0, "the range is a whole number of four-byte records", __LINE__);

	RandomAccess::BumpAllocator allocator(memory, range);
	RandomAccess::Record<uint32> first(allocator);
	expect(first.GetAllocation() == ResultStatus::ok, "the first record is placed", __LINE__);
	equal(static_cast<long long>(first.GetAddress().Value()), static_cast<long long>(range.start), "the first record starts at the range start", __LINE__);
	equal(static_cast<long long>(RandomAccess::Record<uint32>::dataSize), 4, "the record size is sizeof(uint32)", __LINE__);

	const uint32 value = 0x11223344u;
	equal(static_cast<long long>(first.Set(value)), static_cast<long long>(ResultStatus::ok), "the record is written", __LINE__);

	uint8 raw[4] = { 0, 0, 0, 0 };
	expect(memory.Read(range.start, std::span<uint8>(raw)) == ResultStatus::ok, "the record bytes can be read from the memory", __LINE__);
	uint32 rawValue = 0;
	std::memcpy(&rawValue, raw, sizeof(rawValue));
	equal(static_cast<long long>(rawValue), static_cast<long long>(value), "the memory holds the value at the record address", __LINE__);

	Result<uint32> loaded = first.Get();
	expect(loaded.IsOk(), "the record reads back", __LINE__);
	if (loaded.IsOk()) {
		equal(static_cast<long long>(loaded.Value()), static_cast<long long>(value), "the record value is the one written", __LINE__);
	}

	Result<bool> same = first == value;
	expect(same.IsOk() && same.Value(), "== is true for the written value", __LINE__);
	Result<bool> different = first != value;
	expect(different.IsOk() && !different.Value(), "!= is false for the written value", __LINE__);
	Result<bool> less = first < (value + 1u);
	expect(less.IsOk() && less.Value(), "< is true against a larger value", __LINE__);
	Result<bool> notLess = first < value;
	expect(notLess.IsOk() && !notLess.Value(), "< is false against the same value", __LINE__);
	Result<bool> greater = first > (value - 1u);
	expect(greater.IsOk() && greater.Value(), "> is true against a smaller value", __LINE__);
	Result<bool> notGreater = first > value;
	expect(notGreater.IsOk() && !notGreater.Value(), "> is false against the same value", __LINE__);

	// The bytes just outside the range, so a record that leaves the range shows after the fill.
	const uint8 sentinel = 0xA5;
	bool hasByteBefore = range.start > 0;
	bool hasByteAfter = range.end < memory.GetCapacity();

	if (hasByteBefore) {
		expect(memory.Write(range.start - 1, std::span<const uint8>(&sentinel, 1)) == ResultStatus::ok, "the byte before the range is written", __LINE__);
	}

	if (hasByteAfter) {
		expect(memory.Write(range.end, std::span<const uint8>(&sentinel, 1)) == ResultStatus::ok, "the byte after the range is written", __LINE__);
	}

	// The records fill the range from its start to its end, and the last one ends exactly at the range end.
	uint64 recordCount = (range.end - range.start) / 4;

	for (uint64 index = 1; index < recordCount; index++) {
		RandomAccess::Record<uint32> record(allocator);
		expect(record.GetAllocation() == ResultStatus::ok, "a record that fits is placed", __LINE__);
		equal(static_cast<long long>(record.GetAddress().Value()), static_cast<long long>(range.start + index * 4), "the records follow each other", __LINE__);
		equal(static_cast<long long>(record.Set(static_cast<uint32>(index))), static_cast<long long>(ResultStatus::ok), "a record that fits is written", __LINE__);
	}

	RandomAccess::Record<uint32> beyond(allocator);
	equal(static_cast<long long>(beyond.GetAllocation()), static_cast<long long>(ResultStatus::outOfRange), "the record past the range end is refused", __LINE__);
	equal(static_cast<long long>(beyond.GetAddress().Error()), static_cast<long long>(ResultStatus::outOfRange), "a refused record has no address", __LINE__);

	Result<uint32> refusedRead = beyond.Get();
	expect(refusedRead.IsErr(), "a refused record does not read", __LINE__);
	equal(static_cast<long long>(refusedRead.Error()), static_cast<long long>(ResultStatus::outOfRange), "the refused read status is outOfRange", __LINE__);
	equal(static_cast<long long>(beyond.Set(1)), static_cast<long long>(ResultStatus::outOfRange), "a refused record does not write", __LINE__);

	if (hasByteBefore) {
		uint8 before = 0;
		expect(memory.Read(range.start - 1, std::span<uint8>(&before, 1)) == ResultStatus::ok, "the byte before the range is read", __LINE__);
		equal(static_cast<long long>(before), static_cast<long long>(sentinel), "no record wrote below the range", __LINE__);
	}

	if (hasByteAfter) {
		uint8 after = 0;
		expect(memory.Read(range.end, std::span<uint8>(&after, 1)) == ResultStatus::ok, "the byte after the range is read", __LINE__);
		equal(static_cast<long long>(after), static_cast<long long>(sentinel), "no record wrote above the range", __LINE__);
	}

	return failures;
}
