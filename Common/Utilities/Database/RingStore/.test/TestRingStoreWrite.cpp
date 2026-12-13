#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>
#include <span>
#include <vector>


// The write and read paths on the W25Q16JV model: append and read back, Find at, before, between and after the records, the page
// split of a slot, the decreasing time that is accepted, the wrap-around with the dropped records counted, the raw sector reads, Poll, and
// Format. Every check reads the flash back through the store or through the raw bytes.


namespace {


using namespace RingStoreTest;


// Every record a cursor reaches from the first record at or after fromTime, in store order. invalidData entries are not expected here.
std::vector<Sample> ReadFrom(TestStore& store, uint64 fromTime) {
	std::vector<Sample> records;
	TestStore::Cursor cursor;
	ResultStatus status = store.Find<SampleTime>(fromTime, cursor);
	RING_STORE_EQ(status, ResultStatus::ok);
	while (true) {
		Sample sample {};
		status = cursor.Next(sample);
		if (status == ResultStatus::notFound) {
			break;
		}

		RING_STORE_EQ(status, ResultStatus::ok);
		if (status != ResultStatus::ok) {
			break;
		}

		records.push_back(sample);
	}

	return records;
}


// Appends the records of the script from first to last, both included. Each Append must return ok.
void AppendRange(TestStore& store, uint32 first, uint32 last) {
	for (uint32 index = first; index <= last; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}
}


// The records read back match the script records first to last, in order.
void ExpectScript(const std::vector<Sample>& records, uint32 first, uint32 last) {
	RING_STORE_EQ(records.size(), static_cast<long long>(last - first + 1));
	for (uint32 index = 0; index < records.size() && first + index <= last; index++) {
		RING_STORE_TRUE(SameSample(records[index], MakeSample(first + index)));
	}
}


void TestAppendAndReadBack() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	AppendRange(store, 0, 9);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.Counts().recordsAppended, 10);
	ExpectScript(ReadFrom(store, 0), 0, 9);
}


void TestFindAtBeforeBetweenAfter() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	AppendRange(store, 0, 9);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	// At record 4.
	ExpectScript(ReadFrom(store, MakeSample(4).time), 4, 9);
	// Between record 3 and record 4: the first record at or after the time is record 4.
	ExpectScript(ReadFrom(store, MakeSample(3).time + 5), 4, 9);
	// Before the first record: every record.
	ExpectScript(ReadFrom(store, 0), 0, 9);
	// At the last record.
	ExpectScript(ReadFrom(store, MakeSample(9).time), 9, 9);
	// After the last record: nothing.
	RING_STORE_EQ(ReadFrom(store, MakeSample(9).time + 1).size(), 0);
}


void TestEmptyStoreFindsNothing() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	RING_STORE_EQ(store.SectorCount(), 0);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(ReadFrom(store, 0).size(), 0);
}


// A record whose time goes back is accepted: the store keeps no time, and a record is numbered by its position alone.
void TestDecreasingTimeAccepted() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);

	Sample sample = MakeSample(0);
	sample.time = 2000;
	RING_STORE_EQ(store.Append(sample), ResultStatus::ok);
	sample.time = 1999;
	RING_STORE_EQ(store.Append(sample), ResultStatus::ok);
	sample.time = 2000;
	RING_STORE_EQ(store.Append(sample), ResultStatus::ok);
	RING_STORE_EQ(store.Counts().recordsAppended, 3);
	RING_STORE_EQ(store.GetEndPosition(), 3);
}


// Eight records: the seventh slot (at 248) crosses the 256-byte page, so the page is programmed in two parts. The bytes of that slot
// read back with a CRC that matches the reference CRC of its record, and the programs are the header, the full page and the flush.
void TestPageSplitSlot() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	AppendRange(store, 0, 7);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.Counts().programsIssued, 3);
	ExpectScript(ReadFrom(store, 0), 0, 7);

	std::vector<uint8> slot = ReadRaw(rig.flash, 32 + 6 * 36, 36);
	uint32 stored = static_cast<uint32>(slot[32]) | (static_cast<uint32>(slot[33]) << 8U) | (static_cast<uint32>(slot[34]) << 16U) |
		(static_cast<uint32>(slot[35]) << 24U);
	RING_STORE_EQ(stored, ReferenceCrc32(std::span<const uint8>(slot.data(), 32)));
}


// Sixteen KB region (four sectors of 112 slots). 498 records fill the store more than once: sectors 1 and 2 are dropped when the heads
// reach sectors 4 and 5, so 224 records are dropped and the store keeps the 274 records from record 224 to record 497.
void TestWrapDropsOldest() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	AppendRange(store, 0, 497);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	RING_STORE_EQ(store.Counts().recordsAppended, 498);
	RING_STORE_EQ(store.Counts().recordsDropped, 224);
	RING_STORE_EQ(store.SectorCount(), 3);
	std::vector<Sample> kept = ReadFrom(store, 0);
	ExpectScript(kept, 224, 497);
	ExpectScript(ReadFrom(store, MakeSample(300).time), 300, 497);
}


// The raw sectors in store order: the sequence of each header, the length rule, and the index rule.
void TestRawSectorReads() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	AppendRange(store, 0, 497);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	std::vector<uint8> sector(4096, 0);
	for (uint32 position = 0; position < 3; position++) {
		RING_STORE_EQ(store.ReadSectorRaw(position, std::span<uint8>(sector)), ResultStatus::ok);
		uint32 sequence = static_cast<uint32>(sector[8]) | (static_cast<uint32>(sector[9]) << 8U);
		RING_STORE_EQ(sequence, 3U + position);
	}

	std::vector<uint8> shortSector(2048, 0);
	RING_STORE_EQ(store.ReadSectorRaw(0, std::span<uint8>(shortSector)), ResultStatus::invalidParameter);
	RING_STORE_EQ(store.ReadSectorRaw(3, std::span<uint8>(sector)), ResultStatus::outOfRange);
}


// Poll reports an erase in flight as timeout until it has ended. The erase of the sector after the head starts when the head opens:
// record 336 opens the fourth sector of the four-sector region, and its erase takes 45 ms on the simulated clock.
void TestPollFinishesErase() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	AppendRange(store, 0, 336);

	RING_STORE_EQ(store.Poll(0), ResultStatus::timeout);
	RING_STORE_EQ(store.Poll(100), ResultStatus::ok);
	RING_STORE_EQ(store.Poll(0), ResultStatus::ok);
}


// Format erases the region and starts the sequence again at 1.
void TestFormatStartsAgain() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	AppendRange(store, 0, 4);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	RING_STORE_EQ(store.Format(), ResultStatus::ok);
	RING_STORE_EQ(store.SectorCount(), 0);
	RING_STORE_EQ(ReadFrom(store, 0).size(), 0);

	RING_STORE_EQ(store.Append(MakeSample(0)), ResultStatus::ok);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	std::vector<uint8> header = ReadRaw(rig.flash, 0, 32);
	RING_STORE_EQ(static_cast<uint32>(header[8]) | (static_cast<uint32>(header[9]) << 8U), 1U);
	ExpectScript(ReadFrom(store, 0), 0, 0);
}


}


int main() {
	TestAppendAndReadBack();
	TestFindAtBeforeBetweenAfter();
	TestEmptyStoreFindsNothing();
	TestDecreasingTimeAccepted();
	TestPageSplitSlot();
	TestWrapDropsOldest();
	TestRawSectorReads();
	TestPollFinishesErase();
	TestFormatStartsAgain();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreWrite: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreWrite: all checks passed\n");
	return 0;
}
