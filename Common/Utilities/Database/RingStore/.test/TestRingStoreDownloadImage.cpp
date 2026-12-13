#include <StoreImage.h>
#include <SensorRecord.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>
#include <span>
#include <vector>


// The decoder of the ring store download (StoreImage.h), run on a region image that the real store wrote to the W25Q16JV model: a non-wrapped
// image, a record whose CRC is broken, and a ring that wrapped. Every expected value comes from MakeRecord and from the store's own
// counts, never from the decoder's output.


namespace {


using namespace RingStoreTest;


using SensorStore = RingStore::Store<SensorRecord>;


// Erase units of 4 KB, the sector size of the W25Q16JV model, and a region of eight of them starting at unit 0.
constexpr uint32 eraseUnitBytes = 4096U;
constexpr uint32 regionUnits = 8U;
constexpr uint32 imageBytes = eraseUnitBytes * regionUnits;
// The sector header is 32 bytes, and a slot is the 32-byte record and its CRC: 36 bytes, so 112 slots fit a sector.
constexpr uint32 headerBytes = 32U;
constexpr uint32 slotBytes = 36U;
constexpr uint32 slotsPerSector = 112U;


// Every field of the two records is equal.
bool SameRecord(const SensorRecord& left, const SensorRecord& right) {
	bool same = left.unixMs == right.unixMs && left.latitude == right.latitude && left.longitude == right.longitude &&
		left.heartRate == right.heartRate && left.altitude == right.altitude;
	for (uint32 axis = 0; axis < 3U; axis++) {
		same = same && left.gyro[axis] == right.gyro[axis] && left.accel[axis] == right.accel[axis];
	}

	return same;
}


// The record number of a sensor record, from its time, the way MakeRecord builds the times.
uint32 IndexOf(const SensorRecord& record) {
	return static_cast<uint32>((record.unixMs - firstUnixMs) / recordSpacingMs);
}


// The good records of the image in decode order, and the totals of the decode.
std::vector<SensorRecord> DecodeImage(std::span<const uint8> image, RingStoreTool::DecodeTotals& totals) {
	std::vector<SensorRecord> records;
	totals = RingStoreTool::DecodeStoreImage(image, eraseUnitBytes, [&records](uint32, uint32, const SensorRecord& record) {
		records.push_back(record);
	});
	return records;
}


// The whole region of the flash, as the device streams it.
std::vector<uint8> ReadImage(FlashRig& rig) {
	return ReadRaw(rig.flash, 0, imageBytes);
}


// Appends the records of numbers first to last, both included, and flushes them to the part.
void WriteRecords(SensorStore& store, uint32 first, uint32 last) {
	for (uint32 index = first; index <= last; index++) {
		RING_STORE_EQ(store.Append(MakeRecord(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
}


void TestNonWrappedImage() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	const uint32 count = 300U;
	WriteRecords(store, 0, count - 1U);
	RING_STORE_EQ(store.Counts().recordsDropped, 0);

	std::vector<uint8> image = ReadImage(rig);
	RingStoreTool::DecodeTotals totals;
	std::vector<SensorRecord> decoded = DecodeImage(image, totals);

	// 300 records fill three sectors of 112 slots, the last one partly: the other five sectors are blank.
	RING_STORE_EQ(totals.sectorsValid, 3);
	RING_STORE_EQ(totals.sectorsBlank, 5);
	RING_STORE_EQ(totals.sectorsDamaged, 0);
	RING_STORE_EQ(totals.records, count);
	RING_STORE_EQ(totals.crcFailures, 0);
	RING_STORE_EQ(decoded.size(), count);
	RING_STORE_EQ(totals.firstSequence, 1);
	RING_STORE_EQ(totals.lastSequence, 3);
	RING_STORE_TRUE(totals.haveRecords);
	RING_STORE_EQ(totals.firstRecordMs, MakeRecord(0).unixMs);
	RING_STORE_EQ(totals.lastRecordMs, MakeRecord(count - 1U).unixMs);
	for (uint32 index = 0; index < decoded.size() && index < count; index++) {
		RING_STORE_TRUE(SameRecord(decoded[index], MakeRecord(index)));
	}
}


void TestBrokenCrcIsSkipped() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	const uint32 count = 300U;
	WriteRecords(store, 0, count - 1U);

	// Slot 5 of the first sector (the store's first sector is at unit 0) gets one bit flipped in its record bytes, so its CRC fails.
	const uint32 damagedNumber = 5U;
	const uint32 damagedOffset = headerBytes + damagedNumber * slotBytes + 3U;
	std::vector<uint8> image = ReadImage(rig);
	image[damagedOffset] = static_cast<uint8>(image[damagedOffset] ^ 0x01U);

	RingStoreTool::DecodeTotals totals;
	std::vector<SensorRecord> decoded = DecodeImage(image, totals);
	RING_STORE_EQ(totals.crcFailures, 1);
	RING_STORE_EQ(totals.records, count - 1U);
	RING_STORE_EQ(decoded.size(), count - 1U);

	// Every record but the damaged one is found, in order, and the damaged one is absent.
	uint32 expected = 0;
	for (uint32 position = 0; position < decoded.size(); position++) {
		if (expected == damagedNumber) {
			expected++;
		}

		RING_STORE_EQ(IndexOf(decoded[position]), expected);
		RING_STORE_TRUE(SameRecord(decoded[position], MakeRecord(expected)));
		expected++;
	}
}


void TestWrappedRing() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	// 2000 records need more than the eight sectors hold (at most 8 * 112 = 896), so the ring wraps.
	const uint32 count = 2000U;
	WriteRecords(store, 0, count - 1U);
	const uint64 kept = store.Counts().recordsAppended - store.Counts().recordsDropped;
	RING_STORE_TRUE(store.Counts().recordsDropped > 0);

	std::vector<uint8> image = ReadImage(rig);
	RingStoreTool::DecodeTotals totals;
	std::vector<SensorRecord> decoded = DecodeImage(image, totals);
	RING_STORE_EQ(totals.crcFailures, 0);
	RING_STORE_EQ(totals.records, kept);
	RING_STORE_EQ(decoded.size(), kept);
	RING_STORE_TRUE(kept > 0);
	if (decoded.size() != kept || kept == 0) {
		return;
	}

	// The decode runs oldest first: the first record is the oldest one the ring still holds, and the records that follow are the next
	// numbers with no gap, the last one being the last record written.
	const uint32 firstNumber = static_cast<uint32>(count - kept);
	for (uint32 position = 0; position < decoded.size(); position++) {
		RING_STORE_TRUE(SameRecord(decoded[position], MakeRecord(firstNumber + position)));
	}

	RING_STORE_EQ(IndexOf(decoded.front()), firstNumber);
	RING_STORE_EQ(IndexOf(decoded.back()), count - 1U);
	RING_STORE_EQ(totals.firstRecordMs, MakeRecord(firstNumber).unixMs);
	RING_STORE_EQ(totals.lastRecordMs, MakeRecord(count - 1U).unixMs);
}


// The capacity the download tool prints: the region's erase units, less the one kept erased for erase-ahead, times the slots that fit in
// one unit. The default region is 15 MB (15728640 bytes) of 64 KB units: 240 units, 239 usable. A unit holds (65536 - 32 header) / 36
// = 1819 slots of a 32-byte record and its 4-byte CRC, so 239 * 1819 = 434741. The 4 KB geometry of this file: 8 units of 4096 bytes,
// 7 usable, and (4096 - 32) / 36 = 112 slots per unit, so 7 * 112 = 784.
void TestUsableRecordCount() {
	RING_STORE_EQ(RingStoreTool::UsableRecordCount(15728640U, 65536U, 32U), 434741);
	RING_STORE_EQ(RingStoreTool::UsableRecordCount(imageBytes, eraseUnitBytes, 32U), 784);
}


}


// A record whose time goes back is reported as one time step at its position, by how much the time went back. The positions of the first
// and the last good record are the store's numbers: 0, and the count less one. Record 150 is written with its time 900000 ms earlier.
void TestTimeStepReported() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	SensorStore store(rig.flash, RingStore::Region{ 0, regionUnits });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	const uint32 count = 300U;
	for (uint32 index = 0; index < count; index++) {
		SensorRecord record = MakeRecord(index);
		if (index == 150U) {
			record.unixMs = MakeRecord(150U).unixMs - 900000ULL;
		}

		RING_STORE_EQ(store.Append(record), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	std::vector<uint8> image = ReadImage(rig);
	RingStoreTool::DecodeTotals totals;
	DecodeImage(image, totals);
	RING_STORE_EQ(totals.firstPosition, 0);
	RING_STORE_EQ(totals.lastPosition, count - 1U);
	RING_STORE_EQ(totals.timeSteps.size(), 1);
	if (totals.timeSteps.size() == 1) {
		RING_STORE_EQ(totals.timeSteps[0].position, 150);
		RING_STORE_EQ(totals.timeSteps[0].movedBackMs, MakeRecord(149U).unixMs - (MakeRecord(150U).unixMs - 900000ULL));
	}
}


int main() {
	TestNonWrappedImage();
	TestBrokenCrcIsSkipped();
	TestWrappedRing();
	TestUsableRecordCount();
	TestTimeStepReported();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreDownloadImage: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreDownloadImage: all checks passed\n");
	return 0;
}
