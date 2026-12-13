#include <Drivers/Memory/Nor/SpiNorBlockView.h>
#include <Utilities/Database/RingStore/RingStore.h>
#include "TestSupport.h"
#include <cstdio>
#include <vector>


// The ring store over a 64 KB erase view of the SPI NOR: Format, Append across two 64 KB sectors, Mount again, and Find. The other
// ring store tests run over the 4 KB sector of the part; this one checks that a larger erase unit lays the sectors on the blocks.


namespace {


using namespace RingStoreTest;


using BlockView = SpiNorBlockView<SpiNor<Address3>, 65536U>;
using BlockStore = RingStore::Store<Sample, SampleTime>;


// The W25Q16JV model behind the 64 KB view. Start initialises the part at simulated time zero.
struct BlockRig {
	SimSpiNor chip;
	SpiFlashBus<SimSpiNor> bus;
	SpiNor<Address3> flash;
	BlockView view;


	BlockRig() : chip(FlashRig::Fixture()), bus(chip), flash(bus, FlashRig::PartConfig()), view(flash) {
	}


	ResultStatus Start() {
		VhalSim::SetMs(0);
		return flash.Init();
	}
};


// Every record a cursor reaches from fromTime, in store order. Each Next must return ok until notFound.
std::vector<Sample> ReadFrom(BlockStore& store, uint64 fromTime) {
	std::vector<Sample> records;
	BlockStore::Cursor cursor;
	RING_STORE_EQ(store.Find(fromTime, cursor), ResultStatus::ok);
	while (true) {
		Sample sample {};
		ResultStatus status = cursor.Next(sample);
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


// Two 64 KB sectors: about 1820 records of 36 bytes fill one, so 3000 records span the first two.
void TestFormatAppendMountFind() {
	BlockRig rig;
	RING_STORE_EQ(rig.Start(), ResultStatus::ok);

	constexpr uint32 sampleCount = 3000U;
	constexpr uint32 splitIndex = 2000U;
	const RingStore::Region region{ 0, 8 };

	BlockStore store(rig.view, region);
	RING_STORE_EQ(store.Mount(), ResultStatus::ok);
	RING_STORE_EQ(store.Format(), ResultStatus::ok);
	for (uint32 index = 0; index < sampleCount; index++) {
		RING_STORE_EQ(store.Append(MakeSample(index)), ResultStatus::ok);
	}

	RING_STORE_EQ(store.Flush(), ResultStatus::ok);
	RING_STORE_EQ(store.SectorCount(), 2);
	RING_STORE_EQ(store.Counts().recordsAppended, sampleCount);
	RING_STORE_EQ(store.Counts().recordsDropped, 0);

	// A new store over the same part mounts the two sectors and reads back the script.
	BlockStore again(rig.view, region);
	RING_STORE_EQ(again.Mount(), ResultStatus::ok);
	RING_STORE_EQ(again.SectorCount(), 2);

	std::vector<Sample> records = ReadFrom(again, 0);
	RING_STORE_EQ(records.size(), sampleCount);
	for (uint32 index = 0; index < records.size() && index < sampleCount; index++) {
		RING_STORE_TRUE(SameSample(records[index], MakeSample(index)));
	}

	// Find lands on the record at the split index, which is in the second sector.
	std::vector<Sample> tail = ReadFrom(again, MakeSample(splitIndex).time);
	RING_STORE_EQ(tail.size(), sampleCount - splitIndex);
	RING_STORE_TRUE(!tail.empty() && SameSample(tail[0], MakeSample(splitIndex)));

	RING_STORE_EQ(rig.chip.Counters().ignoredWhileBusy, 0);
	RING_STORE_EQ(rig.chip.Counters().writeWithoutWel, 0);
	RING_STORE_EQ(rig.chip.Counters().misalignedErase, 0);
}


}


int main() {
	TestFormatAppendMountFind();

	if (RingStoreTest::failureCount != 0) {
		std::fprintf(stderr, "TestRingStoreBlockView: %d check(s) failed\n", RingStoreTest::failureCount);
		return 1;
	}

	std::printf("TestRingStoreBlockView: all checks passed\n");
	return 0;
}
