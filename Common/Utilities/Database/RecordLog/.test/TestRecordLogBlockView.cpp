#include <Drivers/Memory/Nor/SpiNorBlockView.h>
#include <Utilities/Database/RecordLog/Log.h>
#include "TestSupport.h"
#include <cstdio>
#include <vector>


// The record log over a 64 KB erase view of the SPI NOR: Format, Append across two 64 KB sectors, Mount again, and Find. The other
// record log tests run over the 4 KB sector of the part; this one checks that a larger erase unit lays the sectors on the blocks.


namespace {


using namespace RecordLogTest;


using BlockView = SpiNorBlockView<SpiNor<Address3>, 65536U>;
using BlockLog = RecordLog::Log<Sample, SampleTime>;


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


// Every record a cursor reaches from fromTime, in log order. Each Next must return ok until notFound.
std::vector<Sample> ReadFrom(BlockLog& log, uint64 fromTime) {
	std::vector<Sample> records;
	BlockLog::Cursor cursor;
	RL_EQ(log.Find(fromTime, cursor), ResultStatus::ok);
	while (true) {
		Sample sample {};
		ResultStatus status = cursor.Next(sample);
		if (status == ResultStatus::notFound) {
			break;
		}

		RL_EQ(status, ResultStatus::ok);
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
	RL_EQ(rig.Start(), ResultStatus::ok);

	constexpr uint32 sampleCount = 3000U;
	constexpr uint32 splitIndex = 2000U;
	const RecordLog::Region region{ 0, 8 };

	BlockLog log(rig.view, region);
	RL_EQ(log.Mount(), ResultStatus::ok);
	RL_EQ(log.Format(), ResultStatus::ok);
	for (uint32 index = 0; index < sampleCount; index++) {
		RL_EQ(log.Append(MakeSample(index)), ResultStatus::ok);
	}

	RL_EQ(log.Flush(), ResultStatus::ok);
	RL_EQ(log.SectorCount(), 2);
	RL_EQ(log.Counts().recordsAppended, sampleCount);
	RL_EQ(log.Counts().recordsDropped, 0);

	// A new log over the same part mounts the two sectors and reads back the script.
	BlockLog again(rig.view, region);
	RL_EQ(again.Mount(), ResultStatus::ok);
	RL_EQ(again.SectorCount(), 2);

	std::vector<Sample> records = ReadFrom(again, 0);
	RL_EQ(records.size(), sampleCount);
	for (uint32 index = 0; index < records.size() && index < sampleCount; index++) {
		RL_TRUE(SameSample(records[index], MakeSample(index)));
	}

	// Find lands on the record at the split index, which is in the second sector.
	std::vector<Sample> tail = ReadFrom(again, MakeSample(splitIndex).time);
	RL_EQ(tail.size(), sampleCount - splitIndex);
	RL_TRUE(!tail.empty() && SameSample(tail[0], MakeSample(splitIndex)));

	RL_EQ(rig.chip.Counters().ignoredWhileBusy, 0);
	RL_EQ(rig.chip.Counters().writeWithoutWel, 0);
	RL_EQ(rig.chip.Counters().misalignedErase, 0);
}


}


int main() {
	TestFormatAppendMountFind();

	if (RecordLogTest::failureCount != 0) {
		std::fprintf(stderr, "TestRecordLogBlockView: %d check(s) failed\n", RecordLogTest::failureCount);
		return 1;
	}

	std::printf("TestRecordLogBlockView: all checks passed\n");
	return 0;
}
