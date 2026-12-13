#include <Utilities/Database/RecordLog/Log.h>
#include "TestSupport.h"
#include <array>
#include <cstdio>
#include <span>
#include <vector>


// Recovery of the record log on the W25Q16JV model: Mount after a clean Flush; a power cut before every write command of a short run,
// and inside the program of each one; a torn slot, which ends the log and is never reprogrammed; and a damaged header, which ends the
// older part of the ring. The power cut is the chip model's ArmPowerCut: after it, the chip takes no command and no data.


namespace {


using namespace RecordLogTest;


// Every record a cursor reaches, in log order. A slot with a bad CRC is a torn slot: it is counted and skipped, and the caller decides
// whether that is expected.
std::vector<Sample> ReadRecovered(TestLog& log, uint32& invalidCount) {
	std::vector<Sample> records;
	invalidCount = 0;
	TestLog::Cursor cursor;
	RL_EQ(log.Find(0, cursor), ResultStatus::ok);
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

		RL_EQ(status, ResultStatus::ok);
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
		RL_TRUE(SameSample(records[index], MakeSample(index)));
	}
}


// The script: 130 records in a four-sector region, flushed after records 59, 119 and 129. durable is the count of records a Flush
// returned with the power on, so those records are on the part. The script stops at the power cut, as the processor would.
uint32 RunScript(FlashRig& rig, TestLog& log) {
	uint32 durable = 0;
	for (uint32 step = 0; step < 130; step++) {
		if (rig.chip.PowerLost()) {
			break;
		}

		log.Append(MakeSample(step));
		if (step == 59 || step == 119 || step == 129) {
			log.Flush();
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
	RL_EQ(rig.Start(), ResultStatus::ok);
	TestLog log(rig.flash, RecordLog::Region{ 0, 4 });
	RL_EQ(log.Mount(), ResultStatus::ok);
	RunScript(rig, log);
	const SimNorCounters& counters = rig.chip.Counters();
	return counters.programs + counters.sectorErases + counters.block32Erases + counters.block64Erases + counters.chipErases +
		counters.writeStatusWrites;
}


void TestMountAfterFlush() {
	FlashRig rig;
	RL_EQ(rig.Start(), ResultStatus::ok);
	RecordLog::Region region { 0, 16 };
	TestLog first(rig.flash, region);
	RL_EQ(first.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 300; index++) {
		RL_EQ(first.Append(MakeSample(index)), ResultStatus::ok);
	}
	RL_EQ(first.Flush(), ResultStatus::ok);

	TestLog second(rig.flash, region);
	RL_EQ(second.Mount(), ResultStatus::ok);
	RL_EQ(second.SectorCount(), 3);
	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadRecovered(second, invalidCount);
	RL_EQ(invalidCount, 0);
	RL_EQ(records.size(), 300);
	ExpectPrefix(records);

	// The log goes on from the recovered head: a record earlier than the last one is refused, and a later one is appended.
	RL_EQ(second.Append(MakeSample(0)), ResultStatus::invalidParameter);
	for (uint32 index = 300; index < 306; index++) {
		RL_EQ(second.Append(MakeSample(index)), ResultStatus::ok);
	}
	RL_EQ(second.Flush(), ResultStatus::ok);
	records = ReadRecovered(second, invalidCount);
	RL_EQ(records.size(), 306);
	ExpectPrefix(records);
}


// Every write command of the script is cut in turn, once before it and at three byte counts inside a program. After each cut the
// log mounts, the records it reads are a prefix of the script that holds every record a Flush returned, and the log takes new records.
void TestPowerCutAtEveryWrite() {
	uint32 writes = CountWrites();
	RL_TRUE(writes > 10);
	const uint32 programBytes[] = { 0, 3, 20 };
	for (uint32 cut = 0; cut <= writes; cut++) {
		for (uint32 bytes : programBytes) {
			FlashRig rig;
			RL_EQ(rig.Start(), ResultStatus::ok);
			RecordLog::Region region { 0, 4 };
			TestLog log(rig.flash, region);
			RL_EQ(log.Mount(), ResultStatus::ok);
			rig.chip.ArmPowerCut(cut, bytes);
			uint32 durable = RunScript(rig, log);
			bool cutHappened = rig.chip.PowerLost();
			rig.chip.RestorePower();

			TestLog recovered(rig.flash, region);
			RL_EQ(recovered.Mount(), ResultStatus::ok);
			uint32 invalidCount = 0;
			std::vector<Sample> records = ReadRecovered(recovered, invalidCount);
			RL_TRUE(records.size() >= durable);
			RL_TRUE(records.size() <= 130);
			ExpectPrefix(records);
			if (!cutHappened) {
				RL_EQ(records.size(), 130);
				RL_EQ(invalidCount, 0);
			}

			RL_EQ(recovered.Append(MakeSample(130)), ResultStatus::ok);
			RL_EQ(recovered.Flush(), ResultStatus::ok);
			records = ReadRecovered(recovered, invalidCount);
			RL_TRUE(records.size() >= 1);
			RL_TRUE(SameSample(records[records.size() - 1], MakeSample(130)));
		}
	}
}


// A cut in the middle of the program of the next page leaves a torn slot. The log mounts with the records before it, the torn slot
// is skipped and counted, and it ends the head: the next Append opens a fresh sector, and the torn bytes are never programmed again.
void TestTornSlotEndsLog() {
	FlashRig rig;
	RL_EQ(rig.Start(), ResultStatus::ok);
	RecordLog::Region region { 0, 4 };
	TestLog log(rig.flash, region);
	RL_EQ(log.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 3; index++) {
		RL_EQ(log.Append(MakeSample(index)), ResultStatus::ok);
	}
	RL_EQ(log.Flush(), ResultStatus::ok);

	// The next write command is the flush of records 3 and 4, and 10 of its bytes reach the part: slot 3 is torn.
	rig.chip.ArmPowerCut(0, 10);
	RL_EQ(log.Append(MakeSample(3)), ResultStatus::ok);
	RL_EQ(log.Append(MakeSample(4)), ResultStatus::ok);
	// The power is lost inside this flush, so its result is not checked: the part reads busy from then on, and the wait times out.
	log.Flush();
	RL_TRUE(rig.chip.PowerLost());
	rig.chip.RestorePower();

	std::vector<uint8> torn = ReadRaw(rig.flash, 32 + 3 * 36, 36);
	RL_TRUE(!RecordLog::IsErased(torn));

	TestLog recovered(rig.flash, region);
	RL_EQ(recovered.Mount(), ResultStatus::ok);
	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadRecovered(recovered, invalidCount);
	RL_EQ(records.size(), 3);
	RL_EQ(invalidCount, 1);
	ExpectPrefix(records);

	RL_EQ(recovered.Append(MakeSample(3)), ResultStatus::ok);
	RL_EQ(recovered.Flush(), ResultStatus::ok);
	RL_EQ(recovered.SectorCount(), 2);
	std::vector<uint8> afterAppend = ReadRaw(rig.flash, 32 + 3 * 36, 36);
	RL_TRUE(torn == afterAppend);

	records = ReadRecovered(recovered, invalidCount);
	RL_EQ(records.size(), 4);
	RL_EQ(invalidCount, 1);
	ExpectPrefix(records);
}


// A damaged header in the middle of the ring: the sector behind it is no longer in the log, so the log reads the records from the
// damaged sector on. The header of the head is valid, and the log grows into the next sector as usual.
void TestDamagedHeaderEndsRing() {
	FlashRig rig;
	RL_EQ(rig.Start(), ResultStatus::ok);
	RecordLog::Region region { 0, 4 };
	TestLog log(rig.flash, region);
	RL_EQ(log.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 300; index++) {
		RL_EQ(log.Append(MakeSample(index)), ResultStatus::ok);
	}
	RL_EQ(log.Flush(), ResultStatus::ok);

	// Sector 1 holds sequence 2 (records 112 to 223). Its sequence byte is cleared, so its header CRC fails.
	std::array<uint8, 1> clearByte { 0x00 };
	RawFlashAddress sequenceByte;
	sequenceByte.unit = 4096U + 8U;
	RL_EQ(rig.flash.Program(sequenceByte, std::span<const uint8>(clearByte)), ResultStatus::ok);
	RL_EQ(rig.flash.WaitReady(1000), ResultStatus::ok);

	TestLog recovered(rig.flash, region);
	RL_EQ(recovered.Mount(), ResultStatus::ok);
	RL_EQ(recovered.SectorCount(), 1);
	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadRecovered(recovered, invalidCount);
	RL_EQ(records.size(), 76);
	RL_EQ(invalidCount, 0);
	for (uint32 index = 0; index < records.size(); index++) {
		RL_TRUE(SameSample(records[index], MakeSample(224 + index)));
	}

	// Filling the head to its end opens sector 4 (sequence 4), so the log has two sectors and reads 116 records.
	for (uint32 index = 300; index < 340; index++) {
		RL_EQ(recovered.Append(MakeSample(index)), ResultStatus::ok);
	}
	RL_EQ(recovered.Flush(), ResultStatus::ok);
	RL_EQ(recovered.SectorCount(), 2);
	records = ReadRecovered(recovered, invalidCount);
	RL_EQ(records.size(), 116);
	RL_EQ(invalidCount, 0);
}


}


int main() {
	TestMountAfterFlush();
	TestPowerCutAtEveryWrite();
	TestTornSlotEndsLog();
	TestDamagedHeaderEndsRing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRecordLogRecovery: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRecordLogRecovery: all checks passed\n");
	return 0;
}
