#include <VHAL.h>
#include "MscCdb.h"
#include "MscHost.h"
#include "SimAssert.h"
#include "SimHost.h"
#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>
#include <Drivers/Memory/NOR/SpiNor.h>
#include <Drivers/Memory/NOR/IC/W25Q128JV.h>
#include "SimSpiNor.h"
#include <array>
#include <cstddef>
#include <span>
#include <vector>


// The mass storage function over the raw flash block adapter, as a host test: the host's commands go through MSC and the adapter to a
// chip model of the W25Q128JV. No USB device is opened here; the software controller of the other tests carries the packets. A write
// reaches the chip at the SYNCHRONIZE CACHE, which the adapter flushes, so each test checks the chip after that command.


namespace {


using MscTest::BotHost;
using MscTest::Outcome;
using MscTest::InAddress;
using MscTest::OutAddress;


// The chip part of a rig: a W25Q128JV model, its bus and the NOR driver, initialised.
class PartHolder {
public:
	SimSpiNor chip;
	SpiFlashBus<SimSpiNor> bus;
	SpiNor<Address3> flash;


	PartHolder() : chip(MakeFixture()), bus(chip), flash(bus, MakeConfig()) {
		flash.Init();
	}


private:
	static SimNorFixture MakeFixture() {
		SimNorFixture fixture;
		fixture.capacity = static_cast<uint32>(SpiNorIC::W25Q128JV.capacity);
		fixture.jedecId = SpiNorIC::W25Q128JV.jedecId;
		fixture.deviceId = 0x17;
		fixture.timing = SimNorTiming::Typical();
		return fixture;
	}


	static SpiNor<Address3>::Config MakeConfig() {
		SpiNor<Address3>::Config config;
		config.part = &SpiNorIC::W25Q128JV;
		return config;
	}
};


// The block device of a rig: the adapter over the part, with a block size of BlockBytes. The part is a base, so it outlives the
// adapter that refers to its driver.
template<uint32 BlockBytes>
class RawDisk : private PartHolder, public RawFlashBlockDevice {
public:
	explicit RawDisk(std::span<const uint8> image) : PartHolder(), RawFlashBlockDevice(PartHolder::flash, MakeConfig()) {
		(void)image;
		attachStatus = Attach();
	}


	SimSpiNor& Chip() {
		return PartHolder::chip;
	}


	ResultStatus attachStatus = ResultStatus::notReady;


private:
	static RawFlashBlockDevice::Config MakeConfig() {
		RawFlashBlockDevice::Config config;
		config.blockSize = BlockBytes;
		return config;
	}
};


// One device: the MSC device of the harness over the raw disk, with a data buffer of BufferSize bytes.
template<std::size_t BufferSize, uint32 BlockBytes>
struct Session {
	MscTest::MscDevice<BufferSize, RawDisk<BlockBytes>> fixture;
	BotHost host;
	uint32 tag = 0x700;


	Session() : fixture(), host(fixture.sim, fixture.device) {
		SIM_EXPECT_EQ(fixture.disk.attachStatus, ResultStatus::ok);
		SIM_EXPECT_EQ(fixture.Attach(), ResultStatus::ok);
	}


	Outcome Run(std::span<const uint8> cdb, uint32 length, bool dataIn, std::span<const uint8> out, std::span<uint8> in) {
		tag++;
		return host.Command(tag, cdb, length, dataIn, out, in);
	}
};


// A pattern of count bytes, each byte a function of its position and the seed, so a block in the wrong place shows.
std::vector<uint8> Pattern(std::size_t count, uint32 seed) {
	std::vector<uint8> bytes(count, 0);
	for (std::size_t index = 0; index < count; index++) {
		bytes[index] = static_cast<uint8>((index * 31 + index / 256 * 7 + seed) & 0xFF);
	}
	return bytes;
}


// The chip bytes from offset, for count bytes.
std::vector<uint8> ChipBytes(SimSpiNor& chip, uint32 offset, std::size_t count) {
	std::span<const uint8> array = chip.Array();
	return std::vector<uint8>(array.begin() + offset, array.begin() + offset + count);
}


// READ CAPACITY(10) reports the last block and the block length of the raw geometry: 16 MiB over the block size.
template<std::size_t BufferSize, uint32 BlockBytes>
void ReadCapacityReportsGeometry() {
	Session<BufferSize, BlockBytes> session;
	const std::array<uint8, 10> cdb{ 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	std::array<uint8, 8> capacity{};
	Outcome outcome = session.Run(cdb, 8, true, {}, capacity);
	SIM_EXPECT_EQ(outcome.csw.status, MscStatusPassed);

	uint32 lastBlock = static_cast<uint32>(capacity[0]) << 24 | static_cast<uint32>(capacity[1]) << 16 |
		static_cast<uint32>(capacity[2]) << 8 | static_cast<uint32>(capacity[3]);
	uint32 blockLength = static_cast<uint32>(capacity[4]) << 24 | static_cast<uint32>(capacity[5]) << 16 |
		static_cast<uint32>(capacity[6]) << 8 | static_cast<uint32>(capacity[7]);

	SIM_EXPECT_EQ(blockLength, BlockBytes);
	SIM_EXPECT_EQ(lastBlock, (16u * 1024u * 1024u) / BlockBytes - 1);
}


// Writes blocks through MSC, synchronises the cache, and finds the bytes on the chip; then reads them back through MSC.
template<std::size_t BufferSize, uint32 BlockBytes>
void WriteSyncAndReadBack(uint32 firstBlock, uint32 blocks, uint32 seed) {
	Session<BufferSize, BlockBytes> session;
	std::vector<uint8> data = Pattern(static_cast<std::size_t>(blocks) * BlockBytes, seed);

	const std::array<uint8, 10> write = Cdb10(0x2A, firstBlock, static_cast<uint16>(blocks));
	Outcome written = session.Run(write, blocks * BlockBytes, false, data, {});
	SIM_EXPECT_EQ(written.csw.status, MscStatusPassed);
	SIM_EXPECT_EQ(written.dataOut, blocks * BlockBytes);

	const std::array<uint8, 10> sync{ 0x35, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	Outcome synced = session.Run(sync, 0, false, {}, {});
	SIM_EXPECT_EQ(synced.csw.status, MscStatusPassed);

	std::vector<uint8> onChip = ChipBytes(session.fixture.disk.Chip(), firstBlock * BlockBytes, data.size());
	SIM_EXPECT(SimHost::SameBytes(onChip, data));

	std::vector<uint8> back(data.size(), 0);
	const std::array<uint8, 10> read = Cdb10(0x28, firstBlock, static_cast<uint16>(blocks));
	Outcome reread = session.Run(read, blocks * BlockBytes, true, {}, back);
	SIM_EXPECT_EQ(reread.csw.status, MscStatusPassed);
	SIM_EXPECT(SimHost::SameBytes(back, data));
}


void ReadCapacityAt512() {
	ReadCapacityReportsGeometry<512, 512>();
}


void ReadCapacityAt4096() {
	ReadCapacityReportsGeometry<4096, 4096>();
}


void ReadCapacityAt8192() {
	ReadCapacityReportsGeometry<8192, 8192>();
}


void WriteSyncReadAt512() {
	WriteSyncAndReadBack<512, 512>(4, 5, 3);
}


void WriteSyncReadAt4096() {
	WriteSyncAndReadBack<4096, 4096>(1, 2, 9);
}


void WriteSyncReadAt8192() {
	WriteSyncAndReadBack<8192, 8192>(1, 1, 21);
}


// The data buffer must hold whole blocks: a 512-byte buffer over 4096-byte blocks is refused when the function is configured, so the
// device does not attach.
void TestBufferSmallerThanBlockRefused() {
	MscTest::MscDevice<512, RawDisk<4096>> fixture;
	SIM_EXPECT(fixture.Attach() != ResultStatus::ok);
}


} // namespace


int main() {
	ReadCapacityAt512();
	ReadCapacityAt4096();
	ReadCapacityAt8192();
	WriteSyncReadAt512();
	WriteSyncReadAt4096();
	WriteSyncReadAt8192();
	TestBufferSmallerThanBlockRefused();
	return SimTest::Finish("TestMscRawFlash");
}
