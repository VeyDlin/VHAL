#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>
#include <vector>


// GetSectorOfPosition and GetSlotsPerSector on the W25Q16JV model: the sector that holds a position, its erase unit, its sequence and the
// sectors from it to the head. The sectors are contiguous in the region from the tail, so the sectors of a wrapped ring are not in the
// order of their erase units, and a position in a run of skipped sequences gives the next sector.


namespace {


using namespace RingStoreTest;


// The erase units of the region are 4 KB, and a slot of the test record is 36 bytes: a sector holds 112 records after its header.
constexpr uint32 slotsPerSector = 112U;


// 600 records in a four-sector region: the ring keeps the sequences 4 to 6 (see TestRingStorePositions). They are at erase units 3, 0 and 1,
// and the oldest position is 336. The sector of a position is looked up with a rank, so the erase units wrap from 3 to 0 and from 0 to 1.
void TestSectorOfPositionAcrossWrap() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	for (uint32 index = 0; index < 600; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.GetSlotsPerSector(), slotsPerSector);
	RING_STORE_EQ(store.GetOldestPosition(), 336);
	RING_STORE_EQ(store.GetEndPosition(), 600);

	RingStore::SectorPlace place;
	place.index = 77;
	RING_STORE_EQ(store.GetSectorOfPosition(0, place), ResultStatus::outOfRange);
	RING_STORE_EQ(place.index, 77);
	RING_STORE_EQ(store.GetSectorOfPosition(335, place), ResultStatus::outOfRange);
	RING_STORE_EQ(store.GetSectorOfPosition(600, place), ResultStatus::outOfRange);
	RING_STORE_EQ(place.index, 77);

	RING_STORE_EQ(store.GetSectorOfPosition(336, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 3);
	RING_STORE_EQ(place.sequence, 4);
	RING_STORE_EQ(place.sectorsThroughHead, 3);

	RING_STORE_EQ(store.GetSectorOfPosition(447, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 3);
	RING_STORE_EQ(place.sequence, 4);
	RING_STORE_EQ(place.sectorsThroughHead, 3);

	RING_STORE_EQ(store.GetSectorOfPosition(448, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 0);
	RING_STORE_EQ(place.sequence, 5);
	RING_STORE_EQ(place.sectorsThroughHead, 2);

	RING_STORE_EQ(store.GetSectorOfPosition(560, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 1);
	RING_STORE_EQ(place.sequence, 6);
	RING_STORE_EQ(place.sectorsThroughHead, 1);

	RING_STORE_EQ(store.GetSectorOfPosition(599, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 1);
	RING_STORE_EQ(place.sequence, 6);
	RING_STORE_EQ(place.sectorsThroughHead, 1);
}


// Before a Mount the lookup is noInit, and an empty store has no position in range.
void TestSectorOfPositionNeedsMountAndRecords() {
	FlashRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);
	TestStore store(rig.flash, RingStore::Region{ 0, 4 });
	RingStore::SectorPlace place;
	RING_STORE_EQ(store.GetSectorOfPosition(0, place), ResultStatus::noInit);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	RING_STORE_EQ(store.GetSectorOfPosition(0, place), ResultStatus::outOfRange);
	RING_STORE_EQ(store.Append(MakeSample(0)), ResultStatus::ok);
	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.GetSectorOfPosition(0, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 0);
	RING_STORE_EQ(place.sequence, 1);
	RING_STORE_EQ(place.sectorsThroughHead, 1);
}


// The sequence 6 and 7 sectors are damaged, so the ring after the recovery is sequences 4 and 5, and then the next sector is sequence 8 at
// erase unit 1 (see TestRingStorePositions). Positions 560 to 783 hold no record: a position in the skipped run gives sequence 8, the next
// sector, and positions from 784 are in it.
void TestSectorOfPositionAcrossGap() {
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
	RING_STORE_EQ(recovered.Append(MakeSample(600)), ResultStatus::ok);
	RING_STORE_EQ(recovered.Flush(), ResultStatus::ok);
	RING_STORE_EQ(recovered.GetOldestPosition(), 336);
	RING_STORE_EQ(recovered.GetEndPosition(), 785);

	RingStore::SectorPlace place;
	RING_STORE_EQ(recovered.GetSectorOfPosition(447, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 3);
	RING_STORE_EQ(place.sequence, 4);
	RING_STORE_EQ(place.sectorsThroughHead, 3);

	RING_STORE_EQ(recovered.GetSectorOfPosition(448, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 0);
	RING_STORE_EQ(place.sequence, 5);
	RING_STORE_EQ(place.sectorsThroughHead, 2);

	RING_STORE_EQ(recovered.GetSectorOfPosition(560, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 1);
	RING_STORE_EQ(place.sequence, 8);
	RING_STORE_EQ(place.sectorsThroughHead, 1);

	RING_STORE_EQ(recovered.GetSectorOfPosition(783, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 1);
	RING_STORE_EQ(place.sequence, 8);
	RING_STORE_EQ(place.sectorsThroughHead, 1);

	RING_STORE_EQ(recovered.GetSectorOfPosition(784, place), ResultStatus::ok);
	RING_STORE_EQ(place.index, 1);
	RING_STORE_EQ(place.sequence, 8);
	RING_STORE_EQ(place.sectorsThroughHead, 1);

	RING_STORE_EQ(recovered.GetSectorOfPosition(785, place), ResultStatus::outOfRange);
}


}


int main() {
	TestSectorOfPositionAcrossWrap();
	TestSectorOfPositionNeedsMountAndRecords();
	TestSectorOfPositionAcrossGap();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreSectorPlace: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRingStoreSectorPlace: all checks passed\n");
	return 0;
}
