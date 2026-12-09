#include <VHAL.h>
#include <driver/sdmmc_default_configs.h>
#include <driver/sdmmc_host.h>
#include <sd_pwr_ctrl_by_on_chip_ldo.h>
#include <Adapter/Port/ESP32/Common/SDMMCAdapterESP.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

// Host tests for SDMMCAdapterESP, the SDMMC adapter that implements IBlockDevice. The ESP-IDF host and card calls are the stubs in
// shim/driver/sdmmc_host.h and shim/sdmmc_cmd.h, which model a card as an array of sectors and keep every call and every transfer.
// The board is the ESP32-P4 microSD slot: slot 0 on the IOMUX pins, 4-bit, 20 MHz, power from the BSP's on-chip LDO channel 4.


namespace {


int failureCount = 0;


void ExpectTrue(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestSDMMCAdapter.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define SDMMC_TRUE(condition) ExpectTrue((condition), #condition, __LINE__)


constexpr std::size_t sectorBytes = 512;


bool CallsAre(const std::vector<std::string>& expected) {
	if (sdmmcModel.calls.size() != expected.size()) {
		return false;
	}

	for (std::size_t i = 0; i < expected.size(); i++) {
		if (expected[i] != sdmmcModel.calls[i]) {
			return false;
		}
	}

	return true;
}


void ClearCalls() {
	sdmmcModel.calls.clear();
	sdmmcModel.transfers.clear();
}


// The board's parameters: slot 0 on its IOMUX pins, 4-bit, 20 MHz, no power handle.
SDMMCAdapterESP::Parameters BoardParameters() {
	SDMMCAdapterESP::Parameters params;
	params.slot = SDMMC_HOST_SLOT_0;
	params.busWidth = 4;
	params.frequencyKhz = 20000U;
	params.pins.clk = 43;
	params.pins.cmd = 44;
	params.pins.d0 = 39;
	params.pins.d1 = 40;
	params.pins.d2 = 41;
	params.pins.d3 = 42;
	return params;
}


// Fills n bytes with a pattern that differs from block to block.
void FillPattern(uint8* buffer, std::size_t size, uint8 seed) {
	for (std::size_t i = 0; i < size; i++) {
		buffer[i] = static_cast<uint8>(seed + i * 7U);
	}
}


bool SpanIsPattern(std::span<const uint8> data, uint8 seed) {
	for (std::size_t i = 0; i < data.size(); i++) {
		if (data[i] != static_cast<uint8>(seed + i * 7U)) {
			return false;
		}
	}

	return true;
}


bool IsAligned4(const void* pointer) {
	return reinterpret_cast<std::uintptr_t>(pointer) % 4U == 0U;
}


bool IsAligned(const void* pointer, std::size_t alignment) {
	return reinterpret_cast<std::uintptr_t>(pointer) % alignment == 0U;
}


// A card with the given sector count and the given internal-memory cache line (64 is the P4, 0 falls back to 4), and an adapter
// set up on the board's pins.
ResultStatus SetUpBoard(SDMMCAdapterESP& adapter, std::size_t sectors = 128, std::size_t cacheLine = 64) {
	ResetSdmmcModel(512, sectors);
	sdmmcModel.cacheLineBytes = cacheLine;
	return adapter.SetParameters(BoardParameters());
}


// Initialization with a card: the host, the slot and the card probe, in that order, with the board's slot configuration.
void TestInitWithCardProbesThroughHost() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);
	SDMMC_TRUE(CallsAre({ "sdmmc_host_init", "sdmmc_host_init_slot", "sdmmc_card_init" }));

	const sdmmc_slot_config_t& slot = sdmmcModel.slots[SDMMC_HOST_SLOT_0].config;
	SDMMC_TRUE(sdmmcModel.slots[SDMMC_HOST_SLOT_0].inUse);
	SDMMC_TRUE(slot.clk == 43);
	SDMMC_TRUE(slot.cmd == 44);
	SDMMC_TRUE(slot.d0 == 39);
	SDMMC_TRUE(slot.d1 == 40);
	SDMMC_TRUE(slot.d2 == 41);
	SDMMC_TRUE(slot.d3 == 42);
	SDMMC_TRUE(slot.cd == SDMMC_SLOT_NO_CD);
	SDMMC_TRUE(slot.wp == SDMMC_SLOT_NO_WP);
	SDMMC_TRUE(slot.width == 4);
	SDMMC_TRUE(sdmmcModel.cardSlot == SDMMC_HOST_SLOT_0);
	SDMMC_TRUE(sdmmcModel.cardMaxFreqKhz == 20000);

	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::ok);
	SDMMC_TRUE(adapter.IsReadOnly() == ResultStatus::ok);
}


// No card: the probe times out, the adapter releases the slot it took, and nothing is left up.
void TestInitWithoutCardReportsNotExist() {
	ResetSdmmcModel(512, 128);
	sdmmcModel.cardAbsent = true;
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(adapter.SetParameters(BoardParameters()) == ResultStatus::notExist);
	SDMMC_TRUE(CallsAre({ "sdmmc_host_init", "sdmmc_host_init_slot", "sdmmc_card_init", "sdmmc_host_deinit_slot" }));
	SDMMC_TRUE(!sdmmcModel.slots[SDMMC_HOST_SLOT_0].inUse);
	SDMMC_TRUE(!sdmmcModel.hostInitialized);
	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::noInit);
	SDMMC_TRUE(adapter.GetBlockCount() == 0);
	SDMMC_TRUE(adapter.GetBlockSize() == 0);
}


// The block count and size come from the card: 512-byte sectors, and the sector count the probe read.
void TestBlockCountAndSizeFromCard() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter, 3000) == ResultStatus::ok);
	SDMMC_TRUE(adapter.GetBlockSize() == 512);
	SDMMC_TRUE(adapter.GetBlockCount() == 3000);
}


// A never-initialised adapter has no card: the geometry is zero, and every operation says noInit.
void TestNeverInitialisedReportsNoInit() {
	ResetSdmmcModel(512, 128);
	SDMMCAdapterESP adapter;
	uint8 block[sectorBytes] = {};
	SDMMC_TRUE(adapter.GetBlockSize() == 0);
	SDMMC_TRUE(adapter.GetBlockCount() == 0);
	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::noInit);
	SDMMC_TRUE(adapter.Read(0, std::span<uint8>(block)) == ResultStatus::noInit);
	SDMMC_TRUE(adapter.Write(0, std::span<const uint8>(block)) == ResultStatus::noInit);
	SDMMC_TRUE(adapter.Sync() == ResultStatus::noInit);
	SDMMC_TRUE(sdmmcModel.calls.empty());
}


// One block round trip: the write lands in the card and the read returns it, and the neighbouring block stays zero.
void TestReadAndWriteOneBlock() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);
	ClearCalls();

	alignas(4) uint8 written[sectorBytes];
	FillPattern(written, sectorBytes, 0x31);
	SDMMC_TRUE(adapter.Write(3, std::span<const uint8>(written, sectorBytes)) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 1);
	SDMMC_TRUE(sdmmcModel.transfers[0].write);
	SDMMC_TRUE(sdmmcModel.transfers[0].startSector == 3);
	SDMMC_TRUE(sdmmcModel.transfers[0].sectorCount == 1);

	alignas(4) uint8 read[sectorBytes] = {};
	SDMMC_TRUE(adapter.Read(3, std::span<uint8>(read, sectorBytes)) == ResultStatus::ok);
	SDMMC_TRUE(SpanIsPattern(std::span<const uint8>(read, sectorBytes), 0x31));

	alignas(4) uint8 neighbour[sectorBytes] = {};
	SDMMC_TRUE(adapter.Read(2, std::span<uint8>(neighbour, sectorBytes)) == ResultStatus::ok);
	bool neighbourZero = true;
	for (std::size_t i = 0; i < sectorBytes; i++) {
		neighbourZero = neighbourZero && neighbour[i] == 0;
	}
	SDMMC_TRUE(neighbourZero);
}


// Many blocks in one call: the driver is given one transfer that covers the whole span.
void TestReadAndWriteManyBlocks() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);
	ClearCalls();

	alignas(64) uint8 written[4 * sectorBytes];
	FillPattern(written, sizeof(written), 0x52);
	SDMMC_TRUE(adapter.Write(10, std::span<const uint8>(written, sizeof(written))) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 1);
	SDMMC_TRUE(sdmmcModel.transfers[0].sectorCount == 4);

	alignas(64) uint8 read[4 * sectorBytes] = {};
	SDMMC_TRUE(adapter.Read(10, std::span<uint8>(read, sizeof(read))) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 2);
	SDMMC_TRUE(sdmmcModel.transfers[1].sectorCount == 4);
	SDMMC_TRUE(SpanIsPattern(std::span<const uint8>(read, sizeof(read)), 0x52));
}


// Ranges past the last block are outOfRange, and a span that is not a whole number of blocks is invalidParameter. Neither reaches the card.
void TestOutOfRangeAndPartialBlocksAreRefused() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter, 128) == ResultStatus::ok);
	ClearCalls();

	alignas(4) uint8 block[2 * sectorBytes] = {};
	SDMMC_TRUE(adapter.Read(128, std::span<uint8>(block, sectorBytes)) == ResultStatus::outOfRange);
	SDMMC_TRUE(adapter.Read(127, std::span<uint8>(block, 2 * sectorBytes)) == ResultStatus::outOfRange);
	SDMMC_TRUE(adapter.Write(128, std::span<const uint8>(block, sectorBytes)) == ResultStatus::outOfRange);
	SDMMC_TRUE(adapter.Read(0, std::span<uint8>(block, 100)) == ResultStatus::invalidParameter);
	SDMMC_TRUE(adapter.Write(0, std::span<const uint8>(block, 513)) == ResultStatus::invalidParameter);
	SDMMC_TRUE(sdmmcModel.transfers.empty());
}


// The injected read and write errors reach the caller as readError and writeError.
void TestReadAndWriteErrorsAreReported() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);

	alignas(4) uint8 block[sectorBytes] = {};
	sdmmcModel.readFails = true;
	SDMMC_TRUE(adapter.Read(0, std::span<uint8>(block)) == ResultStatus::readError);
	sdmmcModel.readFails = false;
	SDMMC_TRUE(adapter.Read(0, std::span<uint8>(block)) == ResultStatus::ok);

	sdmmcModel.writeFails = true;
	SDMMC_TRUE(adapter.Write(0, std::span<const uint8>(block)) == ResultStatus::writeError);
	sdmmcModel.writeFails = false;
	SDMMC_TRUE(adapter.Write(0, std::span<const uint8>(block)) == ResultStatus::ok);
}


// A card whose sector size is not 512 bytes, and a bus width other than 1 or 4, are refused before the slot is taken.
void TestUnsupportedSectorSizeAndBusWidthAreRefused() {
	ResetSdmmcModel(1024, 64);
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(adapter.SetParameters(BoardParameters()) == ResultStatus::notSupported);
	SDMMC_TRUE(CallsAre({ "sdmmc_host_init", "sdmmc_host_init_slot", "sdmmc_card_init", "sdmmc_host_deinit_slot" }));
	SDMMC_TRUE(!sdmmcModel.hostInitialized);

	ResetSdmmcModel(512, 128);
	SDMMCAdapterESP::Parameters wide = BoardParameters();
	wide.busWidth = 2;
	SDMMCAdapterESP other;
	SDMMC_TRUE(other.SetParameters(wide) == ResultStatus::invalidParameter);
	SDMMC_TRUE(sdmmcModel.calls.empty());
}


// A failed slot init reports error, leaves the adapter uninitialised, and a second SetParameters succeeds.
void TestSlotInitFailureLeavesAdapterUninitialised() {
	ResetSdmmcModel(512, 128);
	sdmmcModel.failCall = "sdmmc_host_init_slot";
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(adapter.SetParameters(BoardParameters()) == ResultStatus::error);
	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::noInit);
	SDMMC_TRUE(!sdmmcModel.slots[SDMMC_HOST_SLOT_0].inUse);

	SDMMC_TRUE(adapter.SetParameters(BoardParameters()) == ResultStatus::ok);
	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::ok);
}


// Deinitialization releases the slot, and the host goes down with it. Every operation then says noInit, and SetParameters brings it back.
void TestDeinitializationReleasesSlotAndHost() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);
	ClearCalls();

	SDMMC_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	SDMMC_TRUE(CallsAre({ "sdmmc_host_deinit_slot" }));
	SDMMC_TRUE(!sdmmcModel.slots[SDMMC_HOST_SLOT_0].inUse);
	SDMMC_TRUE(!sdmmcModel.hostInitialized);

	alignas(4) uint8 block[sectorBytes] = {};
	SDMMC_TRUE(adapter.Read(0, std::span<uint8>(block)) == ResultStatus::noInit);
	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::noInit);

	SDMMC_TRUE(adapter.SetParameters(BoardParameters()) == ResultStatus::ok);
	SDMMC_TRUE(adapter.Read(0, std::span<uint8>(block)) == ResultStatus::ok);
}


// A failing slot release returns error with the slot kept, so a second call finishes the work.
void TestFailedDeinitializationKeepsSlot() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);

	sdmmcModel.failCall = "sdmmc_host_deinit_slot";
	SDMMC_TRUE(adapter.Deinitialization() == ResultStatus::error);
	SDMMC_TRUE(sdmmcModel.slots[SDMMC_HOST_SLOT_0].inUse);
	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::ok);

	SDMMC_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	SDMMC_TRUE(!sdmmcModel.hostInitialized);
}


// The destructor of #117 releases an initialised adapter, and nothing else: a never-initialised adapter, or one already
// deinitialised, makes no host call.
void TestDestructorFollowsState() {
	ResetSdmmcModel(512, 128);
	{
		SDMMCAdapterESP adapter;
		SDMMC_TRUE(adapter.SetParameters(BoardParameters()) == ResultStatus::ok);
		ClearCalls();
	}
	SDMMC_TRUE(CallsAre({ "sdmmc_host_deinit_slot" }));
	SDMMC_TRUE(!sdmmcModel.hostInitialized);

	ResetSdmmcModel(512, 128);
	{
		SDMMCAdapterESP adapter;
	}
	SDMMC_TRUE(sdmmcModel.calls.empty());

	ResetSdmmcModel(512, 128);
	{
		SDMMCAdapterESP adapter;
		SDMMC_TRUE(adapter.SetParameters(BoardParameters()) == ResultStatus::ok);
		SDMMC_TRUE(adapter.Deinitialization() == ResultStatus::ok);
		ClearCalls();
	}
	SDMMC_TRUE(sdmmcModel.calls.empty());
}


// A buffer that is not 4-byte aligned is not handed to the driver. The adapter moves it one block at a time through its
// one-block buffer, and each transfer the driver sees is aligned.
void TestUnalignedBufferUsesOneBlockBounce() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);
	ClearCalls();

	alignas(4) uint8 raw[2 * sectorBytes + 1];
	uint8* unaligned = raw + 1;
	SDMMC_TRUE(!IsAligned4(unaligned));
	FillPattern(unaligned, 2 * sectorBytes, 0x6B);

	SDMMC_TRUE(adapter.Write(20, std::span<const uint8>(unaligned, 2 * sectorBytes)) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 2);
	for (const SdmmcModelTransfer& transfer : sdmmcModel.transfers) {
		SDMMC_TRUE(transfer.sectorCount == 1);
		SDMMC_TRUE(IsAligned4(transfer.buffer));
	}

	ClearCalls();
	alignas(4) uint8 readRaw[2 * sectorBytes + 1] = {};
	uint8* readUnaligned = readRaw + 1;
	SDMMC_TRUE(adapter.Read(20, std::span<uint8>(readUnaligned, 2 * sectorBytes)) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 2);
	for (const SdmmcModelTransfer& transfer : sdmmcModel.transfers) {
		SDMMC_TRUE(transfer.sectorCount == 1);
		SDMMC_TRUE(IsAligned4(transfer.buffer));
	}
	SDMMC_TRUE(SpanIsPattern(std::span<const uint8>(readUnaligned, 2 * sectorBytes), 0x6B));
}


// An aligned buffer goes to the driver whole, as one transfer with the caller's own pointer.
void TestAlignedBufferIsPassedDirect() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter) == ResultStatus::ok);
	ClearCalls();

	alignas(64) uint8 buffer[2 * sectorBytes];
	FillPattern(buffer, sizeof(buffer), 0x17);
	SDMMC_TRUE(adapter.Write(5, std::span<const uint8>(buffer, sizeof(buffer))) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 1);
	SDMMC_TRUE(sdmmcModel.transfers[0].sectorCount == 2);
	SDMMC_TRUE(sdmmcModel.transfers[0].buffer == static_cast<const void*>(buffer));
	SDMMC_TRUE(sdmmcModel.unalignedDriverCalls == 0);
}


// With the P4 line of 64, a span at 4 bytes past a 64-byte boundary is 4-aligned but not line-aligned, so IDF's check fails for it.
// The adapter moves each block through its own buffer, which is line-aligned, and the driver never sees the failing span.
void TestLine64FourAlignedSpanTakesBounce() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter, 128, 64) == ResultStatus::ok);
	ClearCalls();

	alignas(64) uint8 raw[2 * sectorBytes + 64];
	uint8* span = raw + 4;
	SDMMC_TRUE(IsAligned(span, 4));
	SDMMC_TRUE(!IsAligned(span, 64));
	FillPattern(span, 2 * sectorBytes, 0x3C);

	SDMMC_TRUE(adapter.Write(30, std::span<const uint8>(span, 2 * sectorBytes)) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 2);
	for (const SdmmcModelTransfer& transfer : sdmmcModel.transfers) {
		SDMMC_TRUE(transfer.sectorCount == 1);
		SDMMC_TRUE(IsAligned(transfer.buffer, 64));
	}
	SDMMC_TRUE(sdmmcModel.unalignedDriverCalls == 0);

	ClearCalls();
	alignas(64) uint8 readRaw[2 * sectorBytes + 64] = {};
	uint8* readSpan = readRaw + 4;
	SDMMC_TRUE(adapter.Read(30, std::span<uint8>(readSpan, 2 * sectorBytes)) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 2);
	SDMMC_TRUE(sdmmcModel.unalignedDriverCalls == 0);
	SDMMC_TRUE(SpanIsPattern(std::span<const uint8>(readSpan, 2 * sectorBytes), 0x3C));
}


// A line-aligned span of several blocks goes to the driver whole, in one call that IDF's check accepts.
void TestLine64AlignedSpanGoesWhole() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter, 128, 64) == ResultStatus::ok);
	ClearCalls();

	alignas(64) uint8 buffer[2 * sectorBytes] = {};
	SDMMC_TRUE(adapter.Read(40, std::span<uint8>(buffer, sizeof(buffer))) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 1);
	SDMMC_TRUE(sdmmcModel.transfers[0].sectorCount == 2);
	SDMMC_TRUE(sdmmcModel.transfers[0].buffer == static_cast<const void*>(buffer));
	SDMMC_TRUE(sdmmcModel.unalignedDriverCalls == 0);
}


// With a line of 0 IDF's check falls back to 4 bytes, so a 4-aligned span goes whole in one call.
void TestLine0FourAlignedSpanGoesWhole() {
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(SetUpBoard(adapter, 128, 0) == ResultStatus::ok);
	ClearCalls();

	alignas(64) uint8 raw[2 * sectorBytes + 64] = {};
	uint8* span = raw + 4;
	SDMMC_TRUE(IsAligned(span, 4));
	SDMMC_TRUE(adapter.Read(40, std::span<uint8>(span, 2 * sectorBytes)) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.transfers.size() == 1);
	SDMMC_TRUE(sdmmcModel.transfers[0].sectorCount == 2);
	SDMMC_TRUE(sdmmcModel.transfers[0].buffer == static_cast<const void*>(span));
	SDMMC_TRUE(sdmmcModel.unalignedDriverCalls == 0);
}


// The P4 refuses a pin of slot 0 that is not its IOMUX pin, before the IDF host is called: the driver would route it through the GPIO
// matrix, which slot 0 lacks (sdmmc_ll.h:89). The refusal is invalidParameter and no IDF call is made.
void TestSlotZeroRefusesNonIomuxPin() {
	ResetSdmmcModel(512, 128);
	SDMMCAdapterESP::Parameters params = BoardParameters();
	params.pins.clk = 42;
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(adapter.SetParameters(params) == ResultStatus::invalidParameter);
	SDMMC_TRUE(sdmmcModel.calls.empty());
	SDMMC_TRUE(adapter.IsPresent() == ResultStatus::noInit);
}


// A partly set set of IOMUX pins is refused as well: the driver would take the unset data line for a matrix route.
void TestSlotZeroRefusesPartlySetPins() {
	ResetSdmmcModel(512, 128);
	SDMMCAdapterESP::Parameters params = BoardParameters();
	params.pins.d3 = 0;
	SDMMCAdapterESP adapter;
	SDMMC_TRUE(adapter.SetParameters(params) == ResultStatus::invalidParameter);
	SDMMC_TRUE(sdmmcModel.calls.empty());
}


// Unset pins mean the slot's IOMUX pins, which the driver uses, and slot 1 may route through the GPIO matrix.
void TestSlotZeroAcceptsUnsetPinsAndSlotOneMatrixPins() {
	ResetSdmmcModel(512, 128);
	SDMMCAdapterESP::Parameters unset = BoardParameters();
	unset.pins = {};
	SDMMCAdapterESP first;
	SDMMC_TRUE(first.SetParameters(unset) == ResultStatus::ok);
	SDMMC_TRUE(first.Deinitialization() == ResultStatus::ok);

	SDMMCAdapterESP::Parameters matrix = BoardParameters();
	matrix.slot = SDMMC_HOST_SLOT_1;
	matrix.pins.clk = 42;
	SDMMCAdapterESP second;
	SDMMC_TRUE(second.SetParameters(matrix) == ResultStatus::ok);
}


// The power handle the BSP made is the one the host gets. The adapter does not free it: after deinitialization the BSP still
// owns it, and it deletes it itself.
void TestPowerHandleBelongsToBsp() {
	sd_pwr_ctrl_ldo_config_t ldo = {};
	ldo.ldo_chan_id = 4;
	sd_pwr_ctrl_handle_t powerControl = nullptr;
	SDMMC_TRUE(sd_pwr_ctrl_new_on_chip_ldo(&ldo, &powerControl) == ESP_OK);
	SDMMC_TRUE(powerControl != nullptr);

	ResetSdmmcModel(512, 128);
	SDMMCAdapterESP adapter;
	SDMMCAdapterESP::Parameters params = BoardParameters();
	params.powerControl = powerControl;
	SDMMC_TRUE(adapter.SetParameters(params) == ResultStatus::ok);
	SDMMC_TRUE(sdmmcModel.cardPowerHandle == powerControl);

	SDMMC_TRUE(adapter.Deinitialization() == ResultStatus::ok);
	SDMMC_TRUE(sdPwrCtrlModel.deleted == 0);
	SDMMC_TRUE(sd_pwr_ctrl_del_on_chip_ldo(powerControl) == ESP_OK);
	SDMMC_TRUE(sdPwrCtrlModel.deleted == 1);
}


}


int main() {
	TestInitWithCardProbesThroughHost();
	TestInitWithoutCardReportsNotExist();
	TestBlockCountAndSizeFromCard();
	TestNeverInitialisedReportsNoInit();
	TestReadAndWriteOneBlock();
	TestReadAndWriteManyBlocks();
	TestOutOfRangeAndPartialBlocksAreRefused();
	TestReadAndWriteErrorsAreReported();
	TestUnsupportedSectorSizeAndBusWidthAreRefused();
	TestSlotInitFailureLeavesAdapterUninitialised();
	TestDeinitializationReleasesSlotAndHost();
	TestFailedDeinitializationKeepsSlot();
	TestDestructorFollowsState();
	TestUnalignedBufferUsesOneBlockBounce();
	TestAlignedBufferIsPassedDirect();
	TestLine64FourAlignedSpanTakesBounce();
	TestLine64AlignedSpanGoesWhole();
	TestLine0FourAlignedSpanGoesWhole();
	TestSlotZeroRefusesNonIomuxPin();
	TestSlotZeroRefusesPartlySetPins();
	TestSlotZeroAcceptsUnsetPinsAndSlotOneMatrixPins();
	TestPowerHandleBelongsToBsp();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestSDMMCAdapter: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestSDMMCAdapter: all checks passed\n");
	return 0;
}
