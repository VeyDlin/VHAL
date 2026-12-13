#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <array>
#include <cstdio>
#include <span>
#include <vector>


// Recovery of the ring store on the W25Q16JV model: Mount after a clean Flush; a power cut before every write command of a short run,
// and inside the program of each one; a torn slot, which ends the store and is never reprogrammed; and a damaged header, which ends the
// older part of the ring. The power cut is the chip model's ArmPowerCut: after it, the chip takes no command and no data.


namespace {


using namespace RingStoreTest;


// Every record a cursor reaches, in store order. A slot with a bad CRC is a torn slot: it is counted and skipped, and the caller decides
// whether that is expected.
std::vector<Sample> ReadRecovered(TestStore& store, uint32& invalidCount) {
	std::vector<Sample> records;
	invalidCount = 0;
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Find(0, cursor), ResultStatus::ok);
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

		records.push_back(sample);
	}

	return records;
}


// The records read back are the script records 0 to size-1, in order.
void ExpectPrefix(const std::vector<Sample>& records) {
	for (uint32 index = 0; index < records.size(); index++) {
		RING_STORE_TRUE(SameSample(records[index], MakeSample(index)));
	}
}


// The script: 130 records in a four-sector region, flushed after records 59, 119 and 129. durable is the count of records a Flush
// returned with the power on, so those records are on the part. The script stops at the power cut, as the processor would.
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


// Runs the script once on a power-on chip, and returns the number of write commands it issued.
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


void TestMountAfterFlush() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 16 };
	TestStore first(rig.flash, region);
	RING_STORE_EQ(first.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 300; index++) {
		RING_STORE_EQ(first.Append(MakeSample(index)), ResultStatus::ok);
	}
	RING_STORE_EQ(first.Flush(), ResultStatus::ok);

	TestStore second(rig.flash, region);
	RING_STORE_EQ(second.Mount(), ResultStatus::ok);
	RING_STORE_EQ(second.SectorCount(), 3);
	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadRecovered(second, invalidCount);
	RING_STORE_EQ(invalidCount, 0);
	RING_STORE_EQ(records.size(), 300);
	ExpectPrefix(records);

	// The store goes on from the recovered head: a record earlier than the last one is refused, and a later one is appended.
	RING_STORE_EQ(second.Append(MakeSample(0)), ResultStatus::invalidParameter);
	for (uint32 index = 300; index < 306; index++) {
		RING_STORE_EQ(second.Append(MakeSample(index)), ResultStatus::ok);
	}
	RING_STORE_EQ(second.Flush(), ResultStatus::ok);
	records = ReadRecovered(second, invalidCount);
	RING_STORE_EQ(records.size(), 306);
	ExpectPrefix(records);
}


// Every write command of the script is cut in turn, once before it and at three byte counts inside a program. After each cut the
// store mounts, the records it reads are a prefix of the script that holds every record a Flush returned, and the store takes new records.
void TestPowerCutAtEveryWrite() {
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
			bool cutHappened = rig.chip.PowerLost();
			rig.chip.RestorePower();

			TestStore recovered(rig.flash, region);
			RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
			uint32 invalidCount = 0;
			std::vector<Sample> records = ReadRecovered(recovered, invalidCount);
			RING_STORE_TRUE(records.size() >= durable);
			RING_STORE_TRUE(records.size() <= 130);
			ExpectPrefix(records);
			if (!cutHappened) {
				RING_STORE_EQ(records.size(), 130);
				RING_STORE_EQ(invalidCount, 0);
			}

			RING_STORE_EQ(recovered.Append(MakeSample(130)), ResultStatus::ok);
			RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
			records = ReadRecovered(recovered, invalidCount);
			RING_STORE_TRUE(records.size() >= 1);
			RING_STORE_TRUE(SameSample(records[records.size() - 1], MakeSample(130)));
		}
	}
}


// A cut in the middle of the program of the next page leaves a torn slot. The store mounts with the records before it, the torn slot
// is skipped and counted, and it ends the head: the next Append opens a fresh sector, and the torn bytes are never programmed again.
void TestTornSlotEndsStore() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 4 };
	TestStore store(rig.flash, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 3; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	// The next write command is the flush of records 3 and 4, and 10 of its bytes reach the part: slot 3 is torn.
	rig.chip.ArmPowerCut(0, 10);
	RING_STORE_EQ(store.Append(MakeSample(3)), ResultStatus::ok);
	RING_STORE_EQ(store.Append(MakeSample(4)), ResultStatus::ok);
	// The power is lost inside this flush, so its result is not checked: the part reads busy from then on, and the wait times out.
	store.Flush();
	RING_STORE_TRUE(rig.chip.PowerLost());
	rig.chip.RestorePower();

	std::vector<uint8> torn = ReadRaw(rig.flash, 32 + 3 * 36, 36);
	RING_STORE_TRUE(!RingStore::IsErased(torn));

	TestStore recovered(rig.flash, region);
	RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadRecovered(recovered, invalidCount);
	RING_STORE_EQ(records.size(), 3);
	RING_STORE_EQ(invalidCount, 1);
	ExpectPrefix(records);

	RING_STORE_EQ(recovered.Append(MakeSample(3)), ResultStatus::ok);
	RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
	RING_STORE_EQ(recovered.SectorCount(), 2);
	std::vector<uint8> afterAppend = ReadRaw(rig.flash, 32 + 3 * 36, 36);
	RING_STORE_TRUE(torn == afterAppend);

	records = ReadRecovered(recovered, invalidCount);
	RING_STORE_EQ(records.size(), 4);
	RING_STORE_EQ(invalidCount, 1);
	ExpectPrefix(records);
}


// A damaged header in the middle of the ring: the sector behind it is no longer in the store, so the store reads the records from the
// damaged sector on. The header of the head is valid, and the store grows into the next sector as usual.
void TestDamagedHeaderEndsRing() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	RingStore::Region region { 0, 4 };
	TestStore store(rig.flash, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 300; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);

	// Sector 1 holds sequence 2 (records 112 to 223). Its sequence byte is cleared, so its header CRC fails.
	std::array<uint8, 1> clearByte { 0x00 };
	RawFlashAddress sequenceByte;
	sequenceByte.unit = 4096U + 8U;
	RING_STORE_EQ(rig.flash.Program(sequenceByte, std::span<const uint8>(clearByte)), ResultStatus::ok);
	RING_STORE_EQ(rig.flash.WaitReady(1000), ResultStatus::ok);

	TestStore recovered(rig.flash, region);
	RING_STORE_EQ(recovered.Mount(), ResultStatus::ok);
	RING_STORE_EQ(recovered.SectorCount(), 1);
	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadRecovered(recovered, invalidCount);
	RING_STORE_EQ(records.size(), 76);
	RING_STORE_EQ(invalidCount, 0);
	for (uint32 index = 0; index < records.size(); index++) {
		RING_STORE_TRUE(SameSample(records[index], MakeSample(224 + index)));
	}

	// Filling the head to its end opens sector 4 (sequence 4), so the store has two sectors and reads 116 records.
	for (uint32 index = 300; index < 340; index++) {
		RING_STORE_EQ(recovered.Append(MakeSample(index)), ResultStatus::ok);
	}
	RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
	RING_STORE_EQ(recovered.SectorCount(), 2);
	records = ReadRecovered(recovered, invalidCount);
	RING_STORE_EQ(records.size(), 116);
	RING_STORE_EQ(invalidCount, 0);
}


}


int main() {
	TestMountAfterFlush();
	TestPowerCutAtEveryWrite();
	TestTornSlotEndsStore();
	TestDamagedHeaderEndsRing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreRecovery: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreRecovery: all checks passed\n");
	return 0;
}
