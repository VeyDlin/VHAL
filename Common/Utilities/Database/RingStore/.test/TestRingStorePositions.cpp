#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>
#include <span>
#include <vector>


// Positions of the ring store on the W25Q16JV model. A record's position is the number the store gives it: unique and increasing for the
// life of the region, and kept through a Mount. Positions are dense while nothing is lost, so a record's position is its script number.
// They skip the slots that a torn slot ends and that a damaged slot leaves, and they restart at 0 only after a Format.
//
// The power-cut checks rely on the flush: a record that a Flush returned keeps its position through a cut. A record that the cut lost
// before its Flush gives its position to the next record, since the store has no trace of it.


namespace {


using namespace RingStoreTest;


struct Positioned {
	uint64 position = 0;
	Sample sample {};
};


// Every valid record of the store, each with its position. After a Next that returns a record, the cursor is one position past it, so the
// record's position is GetPosition() less one. invalidCount counts the skipped slots.
std::vector<Positioned> ReadAllPositioned(TestStore& store, uint32& invalidCount) {
	std::vector<Positioned> records;
	invalidCount = 0;
	if (store.GetOldestPosition() == store.GetEndPosition()) {
		return records;
	}

	TestStore::Cursor cursor;
	ResultStatus seekStatus = store.Seek(store.GetOldestPosition(), cursor);
	if (seekStatus == ResultStatus::outOfRange) {
		// Every slot of the store is torn: the oldest slot holds no valid record, and none follows it.
		return records;
	}

	RING_STORE_EQ(seekStatus, ResultStatus::ok);
	while (true) {
		Sample sample {};
		ResultStatus status = cursor.Next(sample);
		if (status == ResultStatus::notFound) {
			break;
		}

		if (status == ResultStatus::invalidData) {
			invalidCount++;
			continue;
		}

		RING_STORE_EQ(status, ResultStatus::ok);
		if (status != ResultStatus::ok) {
			break;
		}

		Positioned entry;
		entry.position = cursor.GetPosition() - 1U;
		entry.sample = sample;
		records.push_back(entry);
	}

	return records;
}


// The script of the recovery test: 130 records in a four-sector region, flushed after records 59, 119 and 129, and stopped at a power cut.
uint32 RunScript(FlashRig& rig, TestStore& store) {
	uint32 durable = 0;
	for (uint32 step = 0; step < 130; step++) {
		if (rig.chip.PowerLost()) {
			break;
		}

		store.Append(MakeSample(step));
		if (step == 59 || step == 119 || step == 129) {
			store.Flush();
			if (!rig.chip.PowerLost()) {
				durable = step + 1;
			}
		}
	}

	return durable;
}


uint32 CountWrites() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	RunScript(rig, store);
	const SimNorCounters& counters = rig.chip.Counters();
	return counters.programs + counters.sectorErases + counters.block32Erases + counters.block64Erases + counters.chipErases +
		counters.writeStatusWrites;
}


// 600 records in a four-sector region: each Append is at the position GetEndPosition gave, which is the record's number. The ring keeps
// three sectors, since one erase unit is kept erased for erase-ahead, so the head is sequence 6 and the oldest sector is sequence 4: the
// oldest position is 336, and 264 records are kept.
void TestPositionsDenseAcrossWrap() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	RING_STORE_EQ(store.GetEndPosition(), 0);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(store.GetEndPosition(), index);
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.GetEndPosition(), 600);
	RING_STORE_EQ(store.GetOldestPosition(), 336);

	uint32 invalidCount = 0;
	std::vector<Positioned> records = ReadAllPositioned(store, invalidCount);
	RING_STORE_EQ(invalidCount, 0);
	RING_STORE_EQ(records.size(), 264);
	for (uint32 index = 0; index < records.size(); index++) {
		RING_STORE_EQ(records[index].position, 336 + index);
		RING_STORE_TRUE(SameSample(records[index].sample, MakeSample(336 + index)));
	}
}


// A second store over the same region, after a Mount, gives the same end, oldest and positions, and its next record is numbered on.
void TestPositionsSurviveMount() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 4 };
	TestStore first(rig.flash, region);
	RING_STORE_EQ(first.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(first.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(first.Flush(), ResultStatus::ok);

	TestStore second(rig.flash, region);
	RING_STORE_EQ(second.Mount(), ResultStatus::ok);
	RING_STORE_EQ(second.GetEndPosition(), 600);
	RING_STORE_EQ(second.GetOldestPosition(), 336);
	uint32 invalidCount = 0;
	std::vector<Positioned> records = ReadAllPositioned(second, invalidCount);
	RING_STORE_EQ(invalidCount, 0);
	RING_STORE_EQ(records.size(), 264);
	for (uint32 index = 0; index < records.size(); index++) {
		RING_STORE_EQ(records[index].position, 336 + index);
	}

	RING_STORE_EQ(second.Append(MakeSample(600)), ResultStatus::ok);
	RING_STORE_EQ(second.Flush(), ResultStatus::ok);
	RING_STORE_EQ(second.GetEndPosition(), 601);
	records = ReadAllPositioned(second, invalidCount);
	RING_STORE_EQ(records.back().position, 600);
	RING_STORE_TRUE(SameSample(records.back().sample, MakeSample(600)));
}


// A power cut before every write command of the script, and inside each program. After the cut and a Mount: the records read back are
// the script's prefix, numbered by their script numbers, with positions that only grow. A record that a Flush returned keeps its position.
// The next record is numbered past every record read. Without a skipped slot (invalidCount 0) the numbers are dense, so the record at
// position k is the script's record k.
void TestPositionsAfterPowerCut() {
	uint32 writes = CountWrites();
	RING_STORE_TRUE(writes > 10);
	const uint32 programBytes[] = { 0, 3, 20 };
	for (uint32 cut = 0; cut <= writes; cut++) {
		for (uint32 bytes : programBytes) {
			FlashRig rig;
			RING_STORE_EQ(rig.Start(), ResultStatus::ok);
			RingStore::Region region { 0, 4 };
			TestStore store(rig.flash, region);
			RING_STORE_EQ(store.Mount(), ResultStatus::ok);
			rig.chip.ArmPowerCut(cut, bytes);
			uint32 durable = RunScript(rig, store);
			rig.chip.RestorePower();

			TestStore recovered(rig.flash, region);
			RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
			uint32 invalidCount = 0;
			std::vector<Positioned> records = ReadAllPositioned(recovered, invalidCount);
			RING_STORE_TRUE(records.size() >= durable);
			for (uint32 index = 0; index < records.size(); index++) {
				RING_STORE_TRUE(SameSample(records[index].sample, MakeSample(index)));
				if (index > 0) {
					RING_STORE_TRUE(records[index].position > records[index - 1].position);
				}

				if (index < durable) {
					RING_STORE_EQ(records[index].position, index);
				}

				if (invalidCount == 0) {
					RING_STORE_EQ(records[index].position, index);
				}
			}

			uint64 end = recovered.GetEndPosition();
			if (!records.empty()) {
				RING_STORE_TRUE(end > records.back().position);
			}

			RING_STORE_EQ(recovered.Append(MakeSample(130)), ResultStatus::ok);
			RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
			records = ReadAllPositioned(recovered, invalidCount);
			RING_STORE_EQ(records.back().position, end);
			RING_STORE_TRUE(SameSample(records.back().sample, MakeSample(130)));
		}
	}
}


// Seek on the 600-record store: a position in the range sets the cursor there, the oldest and the newest are in the range, and the end,
// the positions below the oldest after the wrap, and the positions past the end are outOfRange, which leaves the cursor where it was.
void TestSeekTable() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Seek(400, cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 400);
	Sample sample {};
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(400)));

	RING_STORE_EQ(store.Seek(store.GetOldestPosition(), cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 336);
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(336)));

	RING_STORE_EQ(store.Seek(599, cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(599)));

	RING_STORE_EQ(store.Seek(599, cursor), ResultStatus::ok);
	RING_STORE_EQ(store.Seek(600, cursor), ResultStatus::outOfRange);
	RING_STORE_EQ(store.Seek(1000, cursor), ResultStatus::outOfRange);
	RING_STORE_EQ(cursor.GetPosition(), 599);
	RING_STORE_EQ(store.Seek(335, cursor), ResultStatus::outOfRange);
	RING_STORE_EQ(store.Seek(0, cursor), ResultStatus::outOfRange);
	RING_STORE_EQ(cursor.GetPosition(), 599);
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(599)));
	RING_STORE_EQ(cursor.GetPosition(), 600);
}


// A damaged slot in the middle of the head is passed by Next and counted. A Seek to its position sets the cursor to the next valid record,
// so the result is ok and GetPosition gives the next record's position. The slot is damaged by clearing a bit of its record, which fails its CRC.
void TestSeekOverDamagedSlot() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 4 };
	TestStore store(rig.flash, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 10; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	// Slot 4 of sector 0 starts 32 + 4 * 36 bytes in; its first byte is the record's time, whose low byte is not zero.
	std::array<uint8, 1> clearByte { 0x00 };
	RawFlashAddress slotByte;
	slotByte.unit = 32U + 4U * 36U;
	RING_STORE_EQ(rig.flash.Program(slotByte, std::span<const uint8>(clearByte)), ResultStatus::ok);
	RING_STORE_EQ(rig.flash.WaitReady(1000), ResultStatus::ok);

	TestStore recovered(rig.flash, region);
	RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetEndPosition(), 10);
	uint32 invalidCount = 0;
	std::vector<Positioned> records = ReadAllPositioned(recovered, invalidCount);
	RING_STORE_EQ(invalidCount, 1);
	RING_STORE_EQ(records.size(), 9);
	RING_STORE_EQ(records[3].position, 3);
	RING_STORE_EQ(records[4].position, 5);

	TestStore::Cursor cursor;
	RING_STORE_EQ(recovered.Seek(4, cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 5);
	Sample sample {};
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(5)));
}


// A sector that the store closes early skips the positions of its unused slots, and no record is numbered there. Sector 2 (sequence 2)
// holds records 112 and 113. The flush of records 114 and 115 is cut after 10 bytes, so slot 114 is torn and the head is closed: the next
// record gets position 224, and positions 114 to 223 are skipped.
void TestSkippedPositionsAfterTornSlot() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 4 };
	TestStore store(rig.flash, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 114; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	rig.chip.ArmPowerCut(0, 10);
	RING_STORE_EQ(store.Append(MakeSample(114)), ResultStatus::ok);
	RING_STORE_EQ(store.Append(MakeSample(115)), ResultStatus::ok);
	// The power is lost inside this flush, so its result is not checked.
	store.Flush();
	RING_STORE_TRUE(rig.chip.PowerLost());
	rig.chip.RestorePower();

	TestStore recovered(rig.flash, region);
	RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetOldestPosition(), 0);
	RING_STORE_EQ(recovered.GetEndPosition(), 224);
	uint32 invalidCount = 0;
	std::vector<Positioned> records = ReadAllPositioned(recovered, invalidCount);
	RING_STORE_EQ(invalidCount, 1);
	RING_STORE_EQ(records.size(), 114);
	for (uint32 index = 0; index < records.size(); index++) {
		RING_STORE_EQ(records[index].position, index);
	}

	// Position 150 has no record yet: it is past the last record of the head, so it is outOfRange.
	TestStore::Cursor cursor;
	RING_STORE_EQ(recovered.Seek(150, cursor), ResultStatus::outOfRange);

	RING_STORE_EQ(recovered.Append(MakeSample(114)), ResultStatus::ok);
	RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetEndPosition(), 225);

	// Once record 114 is in the next sector, position 150 is in the skipped slots before it, so the cursor goes to record 114 at 224.
	RING_STORE_EQ(recovered.Seek(150, cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 224);
	Sample sample {};
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(114)));
}


// Seek on an empty store is outOfRange, since there is no position in its range. A Format starts the positions again at 0.
void TestFormatRestartsPositions() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Seek(0, cursor), ResultStatus::outOfRange);
	for (uint32 index = 0; index < 5; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.GetEndPosition(), 5);
	RING_STORE_EQ(store.Format(), ResultStatus::ok);
	RING_STORE_EQ(store.GetEndPosition(), 0);
	RING_STORE_EQ(store.GetOldestPosition(), 0);
	RING_STORE_EQ(store.Append(MakeSample(0)), ResultStatus::ok);
	RING_STORE_EQ(store.GetEndPosition(), 1);
}


// Every position read in the earlier list names the same record in the later one, where it is still read: a position never names two records.
void ExpectSamePositions(const std::vector<Positioned>& earlier, const std::vector<Positioned>& later) {
	for (const Positioned& entry : earlier) {
		for (const Positioned& other : later) {
			if (other.position == entry.position) {
				RING_STORE_TRUE(SameSample(other.sample, entry.sample));
			}
		}
	}
}


// The head is sequence 6, the second sector of the region. A bit of its header's sequence byte is lost (6 becomes 4), so the header is
// damaged and the store reads sequence 5 as its newest sector. The records of sequence 6 were durable with positions 560 to 599, so the
// next sector takes sequence 7, and positions 560 to 671 are skipped. Positions read before the flip keep their records after it.
void TestBitFlippedNewestHeader() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 4 };
	TestStore store(rig.flash, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	uint32 invalidCount = 0;
	std::vector<Positioned> before = ReadAllPositioned(store, invalidCount);
	RING_STORE_EQ(before.size(), 264);

	// Byte 8 is the sequence. Programming 04h clears the bit of 6 that makes it 4, and the header's CRC no longer checks.
	std::array<uint8, 1> clearBit { 0x04 };
	RawFlashAddress sequenceByte;
	sequenceByte.unit = 4096U + 8U;
	RING_STORE_EQ(rig.flash.Program(sequenceByte, std::span<const uint8>(clearBit)), ResultStatus::ok);
	RING_STORE_EQ(rig.flash.WaitReady(1000), ResultStatus::ok);

	TestStore recovered(rig.flash, region);
	RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetOldestPosition(), 336);
	RING_STORE_EQ(recovered.GetEndPosition(), 672);
	std::vector<Positioned> after = ReadAllPositioned(recovered, invalidCount);
	RING_STORE_EQ(invalidCount, 0);
	RING_STORE_EQ(after.size(), 224);
	RING_STORE_EQ(after.back().position, 559);
	// Position 600 is in the skipped run, and sequence 7 has no record yet: nothing is at or after it, so it is outOfRange.
	TestStore::Cursor cursor;
	RING_STORE_EQ(recovered.Seek(600, cursor), ResultStatus::outOfRange);

	for (uint32 index = 600; index < 800; index++) {
		RING_STORE_EQ(recovered.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetEndPosition(), 872);
	std::vector<Positioned> later = ReadAllPositioned(recovered, invalidCount);
	ExpectSamePositions(before, later);
	RING_STORE_TRUE(!later.empty());
	RING_STORE_EQ(later.back().position, 871);
	RING_STORE_TRUE(SameSample(later.back().sample, MakeSample(799)));

	TestStore remounted(rig.flash, region);
	RING_STORE_EQ(remounted.Mount(), ResultStatus::ok);
	RING_STORE_EQ(remounted.GetEndPosition(), 872);
	RING_STORE_EQ(remounted.GetOldestPosition(), later.front().position);
	std::vector<Positioned> again = ReadAllPositioned(remounted, invalidCount);
	RING_STORE_EQ(again.size(), later.size());
	for (uint32 index = 0; index < again.size(); index++) {
		RING_STORE_EQ(again[index].position, later[index].position);
		RING_STORE_TRUE(SameSample(again[index].sample, later[index].sample));
	}
}


// Two damaged sectors after the newest: sequence 6 (a bit-flipped header) and the sector after it, which is blank and is damaged by a
// byte. Each damaged sector takes one sequence, so the next sector is sequence 8 and positions 672 to 783 are skipped.
void TestDamagedRunSkipsEachSequence() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 4 };
	TestStore store(rig.flash, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	std::array<uint8, 1> clearBit { 0x04 };
	RawFlashAddress sequenceByte;
	sequenceByte.unit = 4096U + 8U;
	RING_STORE_EQ(rig.flash.Program(sequenceByte, std::span<const uint8>(clearBit)), ResultStatus::ok);
	RING_STORE_EQ(rig.flash.WaitReady(1000), ResultStatus::ok);

	std::array<uint8, 1> garbage { 0x00 };
	RawFlashAddress blankSectorByte;
	blankSectorByte.unit = 2U * 4096U;
	RING_STORE_EQ(rig.flash.Program(blankSectorByte, std::span<const uint8>(garbage)), ResultStatus::ok);
	RING_STORE_EQ(rig.flash.WaitReady(1000), ResultStatus::ok);

	TestStore recovered(rig.flash, region);
	RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetEndPosition(), 784);
	RING_STORE_EQ(recovered.Append(MakeSample(600)), ResultStatus::ok);
	RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetEndPosition(), 785);
	uint32 invalidCount = 0;
	std::vector<Positioned> records = ReadAllPositioned(recovered, invalidCount);
	RING_STORE_EQ(records.back().position, 784);
	RING_STORE_TRUE(SameSample(records.back().sample, MakeSample(600)));
}


// A power cut at every write of the script, with every byte of that write torn (0 to 32 bytes programmed). A torn header leaves a damaged
// sector, which the store skips. After each Mount, the positions read are the ones that the next records must not reuse: a record appended
// after the recovery is numbered past every record read, and every position read before an append names the same record after it.
void TestTornHeaderAtEveryByte() {
	uint32 writes = CountWrites();
	RING_STORE_TRUE(writes > 10);
	for (uint32 cut = 0; cut <= writes; cut++) {
		for (uint32 bytes = 0; bytes <= 32; bytes++) {
			FlashRig rig;
			RING_STORE_EQ(rig.Start(), ResultStatus::ok);
			RingStore::Region region { 0, 4 };
			TestStore store(rig.flash, region);
			RING_STORE_EQ(store.Mount(), ResultStatus::ok);
			rig.chip.ArmPowerCut(cut, bytes);
			RunScript(rig, store);
			rig.chip.RestorePower();

			TestStore recovered(rig.flash, region);
			RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
			uint32 invalidCount = 0;
			std::vector<Positioned> first = ReadAllPositioned(recovered, invalidCount);
			uint64 end = recovered.GetEndPosition();
			for (const Positioned& entry : first) {
				RING_STORE_TRUE(entry.position < end);
			}

			for (uint32 index = 0; index < 40; index++) {
				RING_STORE_EQ(recovered.Append(MakeSample(1000 + index)), ResultStatus::ok);
			}

			RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
			std::vector<Positioned> second = ReadAllPositioned(recovered, invalidCount);
			ExpectSamePositions(first, second);
			uint32 newRecords = 0;
			for (const Positioned& entry : second) {
				if (entry.position >= end) {
					RING_STORE_TRUE(SameSample(entry.sample, MakeSample(1000 + newRecords)));
					newRecords++;
				}
			}

			RING_STORE_EQ(newRecords, 40);
		}
	}
}


}


int main() {
	TestPositionsDenseAcrossWrap();
	TestPositionsSurviveMount();
	TestPositionsAfterPowerCut();
	TestSeekTable();
	TestSeekOverDamagedSlot();
	TestSkippedPositionsAfterTornSlot();
	TestFormatRestartsPositions();
	TestBitFlippedNewestHeader();
	TestDamagedRunSkipsEachSequence();
	TestTornHeaderAtEveryByte();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStorePositions: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStorePositions: all checks passed\n");
	return 0;
}
