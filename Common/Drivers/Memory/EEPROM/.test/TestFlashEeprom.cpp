#include <Drivers/Memory/EEPROM/FlashEeprom.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>
#include "PowerCutFlash.h"
#include "RecordTests.h"
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <span>
#include <vector>


// Host tests of FlashEeprom over FlashLog over the power-cut model. The Record<T> body of RecordTests.h runs on it, for chunk sizes 4,
// 8 and 64 and both lookups. A power cut at every byte of a Record<T> write leaves the value old or new. Cross-chunk writes match a
// reference copy, the live set fits exactly at the bound of Init and no further, and the refusals hold before Init and out of range.


namespace {


int failureCount = 0;
int reportedCount = 0;


void Check(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;

		if (reportedCount < 40) {
			reportedCount++;
			std::fprintf(stderr, "TestFlashEeprom.cpp:%d: %s\n", line, expression);
		}
	}
}


#define FE_CHECK(condition) Check((condition), #condition, __LINE__)


void ExpectStatus(ResultStatus actual, ResultStatus expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;

		if (reportedCount < 40) {
			reportedCount++;
			std::fprintf(stderr, "TestFlashEeprom.cpp:%d: %s is %d, expected %d\n", line, expression, static_cast<int>(actual),
				static_cast<int>(expected));
		}
	}
}


#define FE_STATUS(actual, expected) ExpectStatus((actual), (expected), #actual, __LINE__)


using Lookup = EEPROM::Lookup;
using Bytes = std::vector<uint8>;


constexpr uint32 UnitBytes = 512;
constexpr uint32 ProgramBytes = 8;
constexpr uint32 ModelUnits = 2;
constexpr uint32 Capacity = 64;
constexpr uint32 OldValue = 0x11223344U;
constexpr uint32 NewValue = 0xA0B0C0D0U;
constexpr uint32 ProbeValue = 0x5A5A5A5AU;


template<uint32 ChunkSize, Lookup lookup>
using Eeprom = EEPROM::FlashEeprom<Capacity, ChunkSize, lookup>;


// A fresh model of the part for one rewrite rule and write unit. Every model of one configuration is the same, so a dry run and a cut run
// see the same bytes.
PowerCutFlash MakePart(RewriteRule rule, uint32 writeUnit) {
	return PowerCutFlash(ModelUnits, UnitBytes, writeUnit, ProgramBytes, rule, 1U);
}


// Writes value to the record at address 0 of the device, with a fresh allocator, so the record is placed where the setup placed it.
template<typename Memory>
ResultStatus SetRecord(Memory& memory, uint32 value) {
	RandomAccess::BumpAllocator allocator(memory, MemoryRange{ 0, Capacity });
	RandomAccess::Record<uint32> record(allocator);
	return record.Set(value);
}


// Reads the record at address 0. Returns false when the record is not placed there or does not read.
template<typename Memory>
bool ReadRecord(Memory& memory, uint32& value) {
	RandomAccess::BumpAllocator allocator(memory, MemoryRange{ 0, Capacity });
	RandomAccess::Record<uint32> record(allocator);

	if (record.GetAllocation() != ResultStatus::ok || record.GetAddress().Value() != 0) {
		return false;
	}

	Result<uint32> loaded = record.Get();
	if (!loaded.IsOk()) {
		return false;
	}

	value = loaded.Value();
	return true;
}


template<typename Memory>
void CompareAll(Memory& memory, const Bytes& reference) {
	Bytes observed(reference.size(), 0);
	FE_STATUS(memory.Read(0, std::span<uint8>(observed)), ResultStatus::ok);
	FE_CHECK(observed == reference);
}


// The record test of the random-access contracts, run on the emulated device.
template<uint32 ChunkSize, Lookup lookup>
void TestRecordBody() {
	PowerCutFlash flash = MakePart(RewriteRule::clearBits, 1);
	Eeprom<ChunkSize, lookup> eeprom;
	FE_STATUS(eeprom.Init(flash), ResultStatus::ok);
	failureCount += RunRecordTests(eeprom, MemoryRange{ 4, 36 });
}


// Builds the device: Init, then the record holds OldValue, and preWrites more writes of OldValue fill the active unit.
template<uint32 ChunkSize, Lookup lookup>
ResultStatus Setup(PowerCutFlash& flash, Eeprom<ChunkSize, lookup>& eeprom, uint32 preWrites) {
	ResultStatus status = eeprom.Init(flash);
	if (status != ResultStatus::ok) {
		return status;
	}

	status = SetRecord(eeprom, OldValue);
	for (uint32 index = 0; index < preWrites && status == ResultStatus::ok; index++) {
		status = SetRecord(eeprom, OldValue);
	}

	return status;
}


// Cuts the power at each byte of one write of NewValue, after a setup of preWrites. After each cut and a reboot, the record reads
// OldValue or NewValue, the part takes a write, and it never programmed a refused byte. The write with no cut leaves NewValue.
// expectErase says whether the measured write runs a compaction, which erases a unit, so the sweep covers the erase.
template<uint32 ChunkSize, Lookup lookup>
void SweepRecordWrite(RewriteRule rule, uint32 writeUnit, uint32 preWrites, bool expectErase) {
	uint64 total = 0;
	{
		PowerCutFlash flash = MakePart(rule, writeUnit);
		Eeprom<ChunkSize, lookup> eeprom;
		FE_STATUS(Setup(flash, eeprom, preWrites), ResultStatus::ok);

		uint64 start = flash.BytesDone();
		uint32 erasesBefore = flash.erases;
		FE_STATUS(SetRecord(eeprom, NewValue), ResultStatus::ok);
		total = flash.BytesDone() - start;
		FE_CHECK((flash.erases > erasesBefore) == expectErase);
	}
	FE_CHECK(total > 0);

	for (uint64 cut = 0; cut <= total; cut++) {
		PowerCutFlash flash = MakePart(rule, writeUnit);
		Eeprom<ChunkSize, lookup> eeprom;
		FE_STATUS(Setup(flash, eeprom, preWrites), ResultStatus::ok);

		flash.CutAt(flash.BytesDone() + cut);
		ResultStatus written = SetRecord(eeprom, NewValue);
		flash.Reboot();

		Eeprom<ChunkSize, lookup> after;
		FE_STATUS(after.Init(flash), ResultStatus::ok);

		uint32 value = 0;
		FE_CHECK(ReadRecord(after, value));
		if (cut == total) {
			FE_STATUS(written, ResultStatus::ok);
			FE_CHECK(value == NewValue);
		} else {
			FE_CHECK(value == OldValue || value == NewValue);
		}

		FE_CHECK(flash.refusals == 0);

		FE_STATUS(SetRecord(after, ProbeValue), ResultStatus::ok);
		FE_CHECK(ReadRecord(after, value) && value == ProbeValue);
	}
}


// Both rewrite rules, each with a measured write that does not compact and one that does.
template<uint32 ChunkSize, Lookup lookup>
void SweepAllRules(uint32 compactingClear, uint32 compactingOnce) {
	SweepRecordWrite<ChunkSize, lookup>(RewriteRule::clearBits, 1, 0, false);
	SweepRecordWrite<ChunkSize, lookup>(RewriteRule::clearBits, 1, compactingClear, true);
	SweepRecordWrite<ChunkSize, lookup>(RewriteRule::once, 8, 0, false);
	SweepRecordWrite<ChunkSize, lookup>(RewriteRule::once, 8, compactingOnce, true);
}


// Writes that cross chunk edges, checked against a reference copy after every tenth write and after a reboot. The writes fill the
// device, so the log compacts many times.
template<uint32 ChunkSize, Lookup lookup>
void TestCrossChunkWrites() {
	PowerCutFlash flash = MakePart(RewriteRule::clearBits, 1);
	Eeprom<ChunkSize, lookup> eeprom;
	FE_STATUS(eeprom.Init(flash), ResultStatus::ok);

	Bytes reference(Capacity, 0xFF);
	CompareAll(eeprom, reference);

	for (uint32 step = 0; step < 300; step++) {
		uint32 address = (step * 13) % Capacity;
		uint32 length = 1 + (step * 7) % (Capacity - address);

		Bytes data(length, 0);
		for (uint32 index = 0; index < length; index++) {
			data[index] = static_cast<uint8>(step * 31 + index * 17 + 3);
		}

		FE_STATUS(eeprom.Write(address, std::span<const uint8>(data)), ResultStatus::ok);
		std::copy(data.begin(), data.end(), reference.begin() + static_cast<std::ptrdiff_t>(address));

		if (step % 10 == 9) {
			CompareAll(eeprom, reference);
		}
	}

	Eeprom<ChunkSize, lookup> again;
	FE_STATUS(again.Init(flash), ResultStatus::ok);
	CompareAll(again, reference);

	FE_CHECK(flash.erases > 0);
	FE_CHECK(flash.refusals == 0);
}


// Init accepts a device whose live chunks, copy-complete record and one more record fit one unit, and refuses one chunk more with
// outOfMemory, before it writes anything. Every chunk is written three times on the accepted device, so each compaction is checked.
template<uint32 Size, uint32 ChunkSize, Lookup lookup>
void FitCase(RewriteRule rule, uint32 writeUnit, bool fits) {
	PowerCutFlash flash = MakePart(rule, writeUnit);
	EEPROM::FlashEeprom<Size, ChunkSize, lookup> eeprom;
	ResultStatus status = eeprom.Init(flash);

	if (!fits) {
		FE_STATUS(status, ResultStatus::outOfMemory);
		FE_CHECK(flash.BytesDone() == 0);
		FE_CHECK(eeprom.GetCapacity() == 0);
		return;
	}

	FE_STATUS(status, ResultStatus::ok);
	FE_CHECK(eeprom.GetCapacity() == Size);

	constexpr uint32 chunkCount = Size / ChunkSize;
	for (uint32 pass = 0; pass < 3; pass++) {
		for (uint32 chunk = 0; chunk < chunkCount; chunk++) {
			Bytes data(ChunkSize, static_cast<uint8>(pass * 16 + chunk));
			FE_STATUS(eeprom.Write(chunk * ChunkSize, std::span<const uint8>(data)), ResultStatus::ok);
		}
	}

	FE_CHECK(flash.erases > 0);
	FE_CHECK(flash.refusals == 0);
}


// The fit bound of one chunk size and write unit: the largest device that Init accepts, and the first one it refuses.
template<uint32 MaxSize, uint32 FirstRefusedSize, uint32 ChunkSize>
void FitBound(RewriteRule rule, uint32 writeUnit) {
	FitCase<MaxSize, ChunkSize, Lookup::scan>(rule, writeUnit, true);
	FitCase<MaxSize, ChunkSize, Lookup::mirror>(rule, writeUnit, true);
	FitCase<FirstRefusedSize, ChunkSize, Lookup::scan>(rule, writeUnit, false);
	FitCase<FirstRefusedSize, ChunkSize, Lookup::mirror>(rule, writeUnit, false);
}


// Before Init the device reports capacity 0 and refuses every call with noInit. A part of capacity 0 is noInit as well. After Init the
// range checks hold at the capacity, and a fresh device reads 0xFF.
void TestRefusals() {
	PowerCutFlash flash = MakePart(RewriteRule::clearBits, 1);
	EEPROM::FlashEeprom<Capacity, 8, Lookup::scan> eeprom;

	FE_CHECK(eeprom.GetCapacity() == 0);
	Bytes one(1, 0xA5);
	FE_STATUS(eeprom.Read(0, std::span<uint8>(one)), ResultStatus::noInit);
	FE_STATUS(eeprom.Write(0, std::span<const uint8>(one)), ResultStatus::noInit);

	RawFlashGeometry original = flash.GetGeometry();
	RawFlashGeometry empty = original;
	empty.capacity = 0;
	flash.OverrideGeometry(empty);
	FE_STATUS(eeprom.Init(flash), ResultStatus::noInit);
	FE_CHECK(eeprom.GetCapacity() == 0);
	flash.OverrideGeometry(original);

	// A part with no erase unit cannot hold a log, so Init refuses it before it writes anything.
	RawFlashGeometry noErase = original;
	noErase.eraseSize = 0;
	flash.OverrideGeometry(noErase);
	FE_STATUS(eeprom.Init(flash), ResultStatus::invalidParameter);
	FE_CHECK(flash.BytesDone() == 0);
	flash.OverrideGeometry(original);

	FE_STATUS(eeprom.Init(flash), ResultStatus::ok);
	FE_CHECK(eeprom.GetCapacity() == Capacity);

	Bytes unwritten(Capacity, 0xFF);
	CompareAll(eeprom, unwritten);

	FE_STATUS(eeprom.Write(Capacity - 4, std::span<const uint8>(Bytes(8, 0x11))), ResultStatus::outOfRange);
	FE_STATUS(eeprom.Read(Capacity + 1, std::span<uint8>(one)), ResultStatus::outOfRange);
	FE_STATUS(eeprom.Write(Capacity, std::span<const uint8>()), ResultStatus::ok);
	FE_STATUS(eeprom.Read(Capacity, std::span<uint8>()), ResultStatus::ok);
	FE_CHECK(flash.refusals == 0);
}


// The chunk count of the largest device the key range allows: 0xFFF0 chunks, so the largest key is below the reserved keys.
void TestLargestKeyRange() {
	static_assert(sizeof(EEPROM::FlashEeprom<65520U * 4U, 4>) > 0, "FlashEeprom: the largest chunk count is refused");
	static_assert(sizeof(EEPROM::FlashEeprom<65520U * 8U, 8, Lookup::mirror>) > 0, "FlashEeprom: the largest mirror is refused");
}


}


int main() {
	TestRecordBody<4, Lookup::scan>();
	TestRecordBody<4, Lookup::mirror>();
	TestRecordBody<8, Lookup::scan>();
	TestRecordBody<8, Lookup::mirror>();
	TestRecordBody<64, Lookup::scan>();
	TestRecordBody<64, Lookup::mirror>();

	// The compacting setups. With a unit of 512 bytes, a header of 8 and a copy-complete record of 8, a setup of Set plus p writes
	// leaves 16 + (p + 1) * record bytes. The measured write then compacts when that plus one record is past 512: record 12 at p = 40,
	// record 16 at p = 30, record 72 at p = 5.
	SweepAllRules<4, Lookup::scan>(40, 30);
	SweepAllRules<4, Lookup::mirror>(40, 30);
	SweepAllRules<8, Lookup::scan>(30, 30);
	SweepAllRules<8, Lookup::mirror>(30, 30);
	SweepAllRules<64, Lookup::scan>(5, 5);
	SweepAllRules<64, Lookup::mirror>(5, 5);

	TestCrossChunkWrites<4, Lookup::scan>();
	TestCrossChunkWrites<4, Lookup::mirror>();
	TestCrossChunkWrites<8, Lookup::scan>();
	TestCrossChunkWrites<8, Lookup::mirror>();
	TestCrossChunkWrites<64, Lookup::scan>();
	TestCrossChunkWrites<64, Lookup::mirror>();

	// 512-byte units. The live chunks, the copy-complete record (8) and one record must fit with the header (8): 8 + n * record + 8 +
	// record <= 512. Chunk 8 (record 16) takes 30 chunks and refuses 31. Chunk 4 (record 12) takes 40 and refuses 41.
	// Chunk 64 (record 72) takes 5 and refuses 6. Chunk 4 on write unit 8 (record 16) takes 30 and refuses 31.
	FitBound<240, 248, 8>(RewriteRule::clearBits, 1);
	FitBound<160, 164, 4>(RewriteRule::clearBits, 1);
	FitBound<320, 384, 64>(RewriteRule::clearBits, 1);
	FitBound<120, 124, 4>(RewriteRule::once, 8);

	TestRefusals();
	TestLargestKeyRange();

	if (failureCount == 0) {
		std::printf("TestFlashEeprom: all checks passed\n");
		return 0;
	}

	std::printf("TestFlashEeprom: %d check(s) failed\n", failureCount);
	return 1;
}
