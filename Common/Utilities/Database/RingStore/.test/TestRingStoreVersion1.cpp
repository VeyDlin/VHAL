#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <array>
#include <cstdio>
#include <span>
#include <vector>


// Format version 1 is still read: a sector written by the store of commit 0bf024a (format version 1, which keeps the first record's time in
// its header) is read by this store, appended to, and read across with the version 2 sectors that follow it.
//
// The fixture was made with the Dev store of commit 0bf024a and the test record of TestSupport.h: Format, three Append calls of
// MakeSample(0) to MakeSample(2), Flush, then the first 140 bytes of sector 0 (the 32-byte header and the three 36-byte slots). The
// rest of the sector is erased. The fixture is programmed at address 0 of a fresh part, which is how the store wrote it.


namespace {


using namespace RingStoreTest;


// The first 140 bytes of sector 0 as the version 1 store wrote them: sequence 1, first time 1000000, records 0 to 2.
const std::array<uint8, 140> version1Sector = {
	0x52, 0x52, 0x4C, 0x47, 0x01, 0x00, 0x20, 0x00, 0x01, 0x00, 0x00, 0x00,
	0x40, 0x42, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7A, 0x96, 0x8D, 0x12,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x42, 0x0F, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x07, 0x00, 0x34, 0x12, 0x3C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x9E, 0xEB, 0x17, 0x79, 0x4A, 0x42, 0x0F, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0xFF, 0xFF, 0x03, 0x00, 0x05, 0x00,
	0x08, 0x00, 0x34, 0x12, 0x3D, 0x00, 0x00, 0x00, 0xE8, 0x03, 0x00, 0x00,
	0x19, 0xFC, 0xFF, 0xFF, 0x15, 0xDE, 0xF1, 0x1D, 0x54, 0x42, 0x0F, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0xFE, 0xFF, 0x06, 0x00, 0x0A, 0x00,
	0x09, 0x00, 0x34, 0x12, 0x3E, 0x00, 0x00, 0x00, 0xD0, 0x07, 0x00, 0x00,
	0x32, 0xF8, 0xFF, 0xFF, 0x51, 0x85, 0x9B, 0x33,
};


// A fresh part with the version 1 sector programmed at address 0, as the version 1 store left it.
void ProgramVersion1Sector(FlashRig& rig) {
	RawFlashAddress address;
	address.unit = 0;
	RING_STORE_EQ(rig.flash.Program(address, std::span<const uint8>(version1Sector)), ResultStatus::ok);
	RING_STORE_EQ(rig.flash.WaitReady(1000), ResultStatus::ok);
}


// The records of the store in order, from the oldest position, with the count of skipped slots.
std::vector<Sample> ReadSamples(TestStore& store, uint32& invalidCount) {
	std::vector<Sample> records;
	invalidCount = 0;
	if (store.GetOldestPosition() == store.GetEndPosition()) {
		return records;
	}

	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Seek(store.GetOldestPosition(), cursor), ResultStatus::ok);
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


// The version 1 sector is read as the store's first sector: its three records are at positions 0 to 2, and the store ends at 3.
void TestReadsVersion1Sector() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	ProgramVersion1Sector(rig);

	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	RING_STORE_EQ(store.SectorCount(), 1);
	RING_STORE_EQ(store.GetOldestPosition(), 0);
	RING_STORE_EQ(store.GetEndPosition(), 3);

	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadSamples(store, invalidCount);
	RING_STORE_EQ(invalidCount, 0);
	RING_STORE_EQ(records.size(), 3);
	for (uint32 index = 0; index < records.size(); index++) {
		RING_STORE_TRUE(SameSample(records[index], MakeSample(index)));
	}

	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Seek(2, cursor), ResultStatus::ok);
	Sample sample {};
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(2)));
}


// The store appends to the version 1 sector until it is full (112 slots), and then opens version 2 sectors. The positions run across the
// version 1 and version 2 sectors without a gap, Seek works across the boundary, and the version 2 headers have zero bytes in place of the
// time. Mounted again, the mixed ring reads the same.
void TestAppendsAcrossVersion1And2() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	ProgramVersion1Sector(rig);

	RingStore::Region region { 0, 4 };
	TestStore store(rig.flash, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 3; index < 231; index++) {
		RING_STORE_EQ(store.GetEndPosition(), index);
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.SectorCount(), 3);
	RING_STORE_EQ(store.GetOldestPosition(), 0);
	RING_STORE_EQ(store.GetEndPosition(), 231);

	// The version 1 header is still version 1, and the sector opened after it (sequence 2, at 4096) is version 2 with zero time bytes.
	std::vector<uint8> firstHeader = ReadRaw(rig.flash, 0, 32);
	RING_STORE_EQ(firstHeader[4], 1);
	std::vector<uint8> secondHeader = ReadRaw(rig.flash, 4096, 32);
	RING_STORE_EQ(secondHeader[4], 2);
	RING_STORE_EQ(secondHeader[8], 2);
	for (uint32 index = 12; index < 20; index++) {
		RING_STORE_EQ(secondHeader[index], 0);
	}

	uint32 invalidCount = 0;
	std::vector<Sample> records = ReadSamples(store, invalidCount);
	RING_STORE_EQ(invalidCount, 0);
	RING_STORE_EQ(records.size(), 231);
	for (uint32 index = 0; index < records.size(); index++) {
		RING_STORE_TRUE(SameSample(records[index], MakeSample(index)));
	}

	// Seek across the boundary of the version 1 sector (its last record is 111) and the version 2 sector that follows it.
	TestStore::Cursor cursor;
	RING_STORE_EQ(store.Seek(111, cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 111);
	Sample sample {};
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(111)));
	RING_STORE_EQ(store.Seek(112, cursor), ResultStatus::ok);
	RING_STORE_EQ(cursor.GetPosition(), 112);
	RING_STORE_EQ(cursor.Next(sample), ResultStatus::ok);
	RING_STORE_TRUE(SameSample(sample, MakeSample(112)));

	TestStore reopened(rig.flash, region);
	RING_STORE_EQ(reopened.Mount(), ResultStatus::ok);
	RING_STORE_EQ(reopened.SectorCount(), 3);
	RING_STORE_EQ(reopened.GetEndPosition(), 231);
	records = ReadSamples(reopened, invalidCount);
	RING_STORE_EQ(records.size(), 231);
	RING_STORE_EQ(invalidCount, 0);
}


}


int main() {
	TestReadsVersion1Sector();
	TestAppendsAcrossVersion1And2();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreVersion1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreVersion1: all checks passed\n");
	return 0;
}
