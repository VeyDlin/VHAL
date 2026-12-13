#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>
#include <vector>


// Find<keyOf> on the W25Q16JV model. With keys that do not decrease, Find gives the first record at or after the key, as the old time
// search did; a run of equal keys gives its first record. With one backward step, Find gives a lower bound inside a run, which Seek and
// Next can check.


namespace {


using namespace RingStoreTest;


// The records of the runs: each time is held by three records, so every key of a run is equal to the next two.
Sample RunSample(uint32 index) {
	Sample sample = MakeSample(index);
	sample.time = firstSampleTime + static_cast<uint64>(index / 3U) * sampleSpacingMs;
	return sample;
}


// A key that is a record's gyro x value, which is its index in the script. It is an int16, so the key type comes from the key function.
int16 SampleGyroX(const Sample& sample) {
	return sample.gyro[0];
}


// The position of the first record at or after key in the records from first to last, or last when no record is at or after key.
uint64 LowerBoundPosition(uint64 key, uint32 first, uint32 last, uint64 (*keyOfRecord)(uint32)) {
	for (uint32 index = first; index < last; index++) {
		if (keyOfRecord(index) >= key) {
			return index;
		}
	}

	return last;
}


uint64 RunTime(uint32 index) {
	return RunSample(index).time;
}


// The reference for a run of records: the first record of the kept range at or after the time.
void ExpectRunFind(TestStore& store, uint64 time, uint32 keptFirst, uint32 end) {
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Find<SampleTime>(time, cursor), ResultStatus::ok);
	uint64 expected = LowerBoundPosition(time, keptFirst, end, RunTime);
	RING_STORE_EQ(cursor.GetPosition(), expected);
	Sample sample {};
	ResultStatus status = cursor.Next(sample);
	if (expected == end) {
		RING_STORE_EQ(status, ResultStatus::notFound);
		return;
	}

	RING_STORE_EQ(status, ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, RunSample(static_cast<uint32>(expected))));
}


// The 600-record store with runs of three equal times: the first record at or after each time, from before the kept range to past
// its end, equals the reference. The ring keeps records 336 to 599, and a time before them finds the oldest record.
void TestFindRunsMatchLowerBound() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(store.Append(RunSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.GetOldestPosition(), 336);

	// Every run's time (the runs are 0 to 199), the time just after each, and the times before and after the kept range.
	for (uint32 run = 0; run < 202; run++) {
		uint64 time = firstSampleTime + static_cast<uint64>(run) * sampleSpacingMs;
		ExpectRunFind(store, time, 336, 600);
		ExpectRunFind(store, time + 1, 336, 600);
	}

	ExpectRunFind(store, 0, 336, 600);
	ExpectRunFind(store, RunTime(599) + 1, 336, 600);
}


// The same with a key of another type: the record's gyro x, which is its index, as an int16. Key k gives record k, or the oldest record
// when k is below the kept range, and the end when k is past the last record.
void TestFindWithOtherKeyType() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	for (int16 key = 0; key <= 600; key = static_cast<int16>(key + 7)) {
		TestStore::Cursor cursor;
		RING_STORE_EQ(store.Find<&SampleGyroX>(key, cursor), ResultStatus::ok);
		uint64 expected = key < 336 ? 336U : static_cast<uint64>(key);
		RING_STORE_EQ(cursor.GetPosition(), expected);
	}
}


// An empty store gives a cursor at its end, and so does a key past the last record.
void TestFindEmptyAndPastEnd() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Find<SampleTime>(0, cursor), ResultStatus::ok);
	Sample sample {};
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::notFound);

	for (uint32 index = 0; index < 20; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.Find<SampleTime>(MakeSample(19).time + 1, cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 20);
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::notFound);
}


// A store of 300 records whose time goes back by 900000 ms at record 150: the record times are 1000000 + 10 * index for index below 150,
// and 1000000 + 10 * index - 900000 from 150 on. Find gives the exact answer for a key that the first sectors reach, and for a key that
// the backward step takes it past, it gives the end, where the exact answer is record 149; Seek and Next from the oldest position give
// the exact answer for every key.
uint64 StepTime(uint32 index) {
	if (index < 150) {
		return firstSampleTime + static_cast<uint64>(index) * sampleSpacingMs;
	}

	return firstSampleTime + static_cast<uint64>(index) * sampleSpacingMs - 900000ULL;
}


// The exact answer, the first record at or after time: a Seek to the oldest position and a Next for each record, whatever the keys do.
uint64 WalkPosition(TestStore& store, uint64 time) {
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Seek(store.GetOldestPosition(), cursor), ResultStatus::ok);
	while (true) {
		Sample sample {};
		ResultStatus status = cursor.Next(sample);
		if (status == ResultStatus::notFound) {
			return store.GetEndPosition();
		}

		if (status == ResultStatus::ok && sample.time >= time) {
			return cursor.GetPosition() - 1U;
		}
	}
}


void TestFindOverBackwardStep() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 300; index++) {
		Sample sample = MakeSample(index);
		sample.time = StepTime(index);
		RING_STORE_EQ(store.Append(sample), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.GetEndPosition(), 300);

	// Record 50 is found exactly: the search stays in the first sector, which the backward step does not reach.
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Find<SampleTime>(StepTime(50), cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 50);

	// The key of record 149 is passed by the search: the sector of record 224, whose first key is below it after the step, is taken as before
	// the key. The cursor lands at the end. The exact answer is record 149, which the walk from the oldest position gives.
	RING_STORE_EQ(store.Find<SampleTime>(StepTime(149), cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 300);
	Sample sample {};
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::notFound);
	RING_STORE_EQ(WalkPosition(store, StepTime(149)), 149);
	RING_STORE_EQ(WalkPosition(store, StepTime(50)), 50);
	// After the step, a time below every record before it is held by record 0, the first in the store's order.
	RING_STORE_EQ(WalkPosition(store, StepTime(299)), 0);
}


}


int main() {
	TestFindRunsMatchLowerBound();
	TestFindWithOtherKeyType();
	TestFindEmptyAndPastEnd();
	TestFindOverBackwardStep();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreKeySearch: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreKeySearch: all checks passed\n");
	return 0;
}
