#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>


// The records of the head that are still in the page buffer. Append returns ok for a record as soon as it is in RAM, so a cursor and a
// Find read it from there, and the bytes of the page not yet programmed are not on the part. On the W25Q16JV the page is 256 bytes and a
// slot is 36 bytes: the seventh slot straddles the first page boundary, and the eighth lies wholly in RAM.


namespace {


using namespace RingStoreTest;


// Reads the store from the first record at or after fromTime, and checks that it holds the records firstIndex to firstIndex + count - 1
// of MakeSample, in order, then the end of the store, and that no slot was skipped for a bad CRC.
void ExpectRecords(TestStore& store, uint64 fromTime, uint32 firstIndex, uint32 count) {
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Find<SampleTime>(fromTime, cursor), ResultStatus::ok);
	for (uint32 index = 0; index < count; index++) {
		Sample sample {};
		RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
		RING_STORE_TRUE(SameSample(sample, MakeSample(firstIndex + index)));
	}

	Sample end {};
	RING_STORE_EQ(cursor.Next(end), ResultStatus::notFound);
	RING_STORE_EQ(store.Counts().recordsInvalid, 0);
}


// Appends count records with no Flush, reads them back, then flushes and reads them back again.
void TestReadBackBeforeAndAfterFlush(uint32 count) {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < count; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	ExpectRecords(store, 0, 0, count);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	ExpectRecords(store, 0, 0, count);
}


// A cursor is opened and read to the end, more records are appended with no Flush, and the same cursor is continued: it sees them.
void TestOpenCursorSeesLaterRecords() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 3; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Find<SampleTime>(0, cursor), ResultStatus::ok);
	for (uint32 index = 0; index < 3; index++) {
		Sample sample {};
		RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
		RING_STORE_TRUE(SameSample(sample, MakeSample(index)));
	}

	Sample end {};
	RING_STORE_EQ(cursor.Next(end), ResultStatus::notFound);

	for (uint32 index = 3; index < 7; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	for (uint32 index = 3; index < 7; index++) {
		Sample sample {};
		RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
		RING_STORE_TRUE(SameSample(sample, MakeSample(index)));
	}

	RING_STORE_EQ(cursor.Next(end), ResultStatus::notFound);
	RING_STORE_EQ(store.Counts().recordsInvalid, 0);
}


// A time that is only in the RAM buffer: Find lands on that record, with no Flush.
void TestFindReachesRecordInRam() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 16 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 8; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	ExpectRecords(store, MakeSample(7).time, 7, 1);
	ExpectRecords(store, MakeSample(6).time, 6, 2);
}


}


int main() {
	TestReadBackBeforeAndAfterFlush(7);
	TestReadBackBeforeAndAfterFlush(8);
	TestReadBackBeforeAndAfterFlush(56);
	TestOpenCursorSeesLaterRecords();
	TestFindReachesRecordInRam();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStorePendingRead: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStorePendingRead: all checks passed\n");
	return 0;
}
