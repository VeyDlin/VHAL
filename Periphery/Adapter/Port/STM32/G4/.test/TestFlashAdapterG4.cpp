#include <Stm32G4FlashSim.h>
#include <VHAL.h>
#include <Adapter/Port/STM32/G4/FLASHAdapterG4.h>
#include <cstdio>


// Register-level cases of the G4 FLASH adapter on the model of Stm32G4FlashSim.h. The page size comes from DBGMCU_IDCODE and the
// flash size, as RM0440 section 3.3.1 and 47.6.1 give them. The erase is started and then waited for, with the caches off between.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapterG4.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define G4_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 Kb = 1024;


// Resets the model to a part of the given identifier and flash size, unlocked or locked, in single or dual-bank mode.
void ResetModel(uint32 deviceId, uint32 flashKb, bool dualBank, bool locked) {
	FakeFlashRegisters = FLASH_TypeDef{};
	FakeDbgmcu.IDCODE = deviceId;
	FakeFlashSizeRegister = flashKb;
	FakeFlashRegisters.ACR = FLASH_ACR_ICEN | FLASH_ACR_DCEN;
	FakeFlashRegisters.OPTR = dualBank ? FLASH_OPTR_DBANK : 0;
	FakeFlashRegisters.CR = locked ? FLASH_CR_LOCK : 0;
}


// An adapter over the whole 512 KB device, or over the first regionBytes of it.
void Bind(FLASHAdapterG4& adapter, uint32 regionBytes) {
	FLASHAdapterG4::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = FLASH_BASE + regionBytes;
	adapter.SetParameters(parameters);
}


// Category 3 at 512 KB in single-bank mode has 4 KB pages, 128 of them, and the datasheet maximum of 25 ms for an erase.
void TestCategory3SingleBankHasFourKbPages() {
	ResetModel(0x469, 512, false, false);
	FLASHAdapterG4 adapter;
	Bind(adapter, 512 * Kb);
	G4_EQ(adapter.GetSectorSize(0), 4096);
	G4_EQ(adapter.GetSectorSize(127), 4096);
	G4_EQ(adapter.GetSectorStart(1), FLASH_BASE + 4096);
	G4_EQ(adapter.GetSectorNumber(FLASH_BASE + 4096 * 127), 127);
	G4_EQ(adapter.GetSectorNumber(FLASH_BASE + 512 * Kb), FLASHAdapterG4::NoSector);
	G4_EQ(adapter.GetEraseTimeoutMs(0), 25);
	G4_EQ(adapter.GetEraseTimeoutMs(128), 0);
}


// The other layouts keep 2 KB pages: category 2 and category 4, category 3 with a smaller flash, and category 3 in dual-bank mode.
void TestOtherLayoutsHaveTwoKbPages() {
	ResetModel(0x468, 128, false, false);
	FLASHAdapterG4 category2;
	Bind(category2, 128 * Kb);
	G4_EQ(category2.GetSectorSize(0), 2048);
	G4_EQ(category2.GetSectorNumber(FLASH_BASE + 2048 * 63), 63);
	G4_EQ(category2.GetSectorNumber(FLASH_BASE + 2048 * 64), FLASHAdapterG4::NoSector);

	ResetModel(0x479, 512, false, false);
	FLASHAdapterG4 category4;
	Bind(category4, 512 * Kb);
	G4_EQ(category4.GetSectorSize(0), 2048);

	ResetModel(0x469, 256, false, false);
	FLASHAdapterG4 smaller;
	Bind(smaller, 256 * Kb);
	G4_EQ(smaller.GetSectorSize(0), 2048);

	ResetModel(0x469, 512, true, false);
	FLASHAdapterG4 dual;
	Bind(dual, 512 * Kb);
	G4_EQ(dual.GetSectorSize(0), 2048);
}


// StartSectorErase sets the page and the start, and leaves the caches off. WaitOperation ends the erase, clears the page-erase bit,
// and restores the caches. A second wait with nothing running is ok.
void TestStartAndWaitErasePage() {
	ResetModel(0x469, 512, false, false);
	FLASHAdapterG4 adapter;
	Bind(adapter, 512 * Kb);

	G4_EQ(adapter.StartSectorErase(5), ResultStatus::ok);
	G4_EQ((FakeFlashRegisters.CR & FLASH_CR_PER) != 0, 1);
	G4_EQ((FakeFlashRegisters.CR & FLASH_CR_PNB_Msk) >> FLASH_CR_PNB_Pos, 5);
	G4_EQ((FakeFlashRegisters.CR & FLASH_CR_STRT) != 0, 1);
	G4_EQ(FakeFlashRegisters.ACR & (FLASH_ACR_ICEN | FLASH_ACR_DCEN), 0);
	G4_EQ(adapter.IsOperationBusy(), false);

	G4_EQ(adapter.WaitOperation(25), ResultStatus::ok);
	G4_EQ((FakeFlashRegisters.CR & FLASH_CR_PER) != 0, 0);
	G4_EQ(FakeFlashRegisters.ACR & (FLASH_ACR_ICEN | FLASH_ACR_DCEN), FLASH_ACR_ICEN | FLASH_ACR_DCEN);
	G4_EQ(adapter.WaitOperation(25), ResultStatus::ok);
}


// The blocking PageErase is a start and a wait, and it leaves the part as the start and the wait do.
void TestBlockingPageErase() {
	ResetModel(0x469, 512, false, false);
	FLASHAdapterG4 adapter;
	Bind(adapter, 512 * Kb);

	uint8* page = reinterpret_cast<uint8*>(static_cast<uintptr_t>(FLASH_BASE + 4096 * 2 + 17));
	G4_EQ(adapter.PageErase(page), ResultStatus::ok);
	G4_EQ((FakeFlashRegisters.CR & FLASH_CR_PER) != 0, 0);
	G4_EQ((FakeFlashRegisters.CR & FLASH_CR_PNB_Msk) >> FLASH_CR_PNB_Pos, 2);
}


// Refused before the flash is touched: a page the device does not have, a page outside the region, and a locked flash.
void TestStartRefusals() {
	ResetModel(0x469, 512, false, false);
	FLASHAdapterG4 adapter;
	Bind(adapter, 512 * Kb);
	G4_EQ(adapter.StartSectorErase(128), ResultStatus::invalidParameter);
	G4_EQ(FakeFlashRegisters.CR & FLASH_CR_PER, 0);

	ResetModel(0x469, 512, false, false);
	FLASHAdapterG4 small;
	Bind(small, 64 * Kb);
	G4_EQ(small.StartSectorErase(40), ResultStatus::invalidParameter);
	G4_EQ(FakeFlashRegisters.CR & FLASH_CR_PER, 0);

	ResetModel(0x469, 512, false, true);
	FLASHAdapterG4 locked;
	Bind(locked, 512 * Kb);
	G4_EQ(locked.StartSectorErase(0), ResultStatus::accessError);
	G4_EQ(FakeFlashRegisters.CR & FLASH_CR_PER, 0);
}


// The busy flag is read from SR.
void TestBusyFlagIsReadFromStatus() {
	ResetModel(0x469, 512, false, false);
	FLASHAdapterG4 adapter;
	Bind(adapter, 512 * Kb);
	G4_EQ(adapter.IsOperationBusy(), false);
	FakeFlashRegisters.SR.value = FLASH_SR_BSY;
	G4_EQ(adapter.IsOperationBusy(), true);
	FakeFlashRegisters.SR.value = 0;
}


// The NMI hook: a double error (ECCD or ECCD2) is handled and its flag cleared, and the address field stays. A corrected error, or no
// error, is not the hook's and is left alone.
void TestEccNmiHook() {
	ResetModel(0x469, 512, false, false);
	G4_EQ(FLASHAdapterG4::HandleNmi(), false);

	FakeFlashRegisters.ECCR.value = FLASH_ECCR_ECCD | 0x1234UL;
	G4_EQ(FLASHAdapterG4::HandleNmi(), true);
	G4_EQ(FakeFlashRegisters.ECCR.value, 0x1234);

	FakeFlashRegisters.ECCR.value = FLASH_ECCR_ECCD2 | 0x5678UL;
	G4_EQ(FLASHAdapterG4::HandleNmi(), true);
	G4_EQ(FakeFlashRegisters.ECCR.value, 0x5678);

	FakeFlashRegisters.ECCR.value = FLASH_ECCR_ECCC | 0x9UL;
	G4_EQ(FLASHAdapterG4::HandleNmi(), false);
	G4_EQ(FakeFlashRegisters.ECCR.value, FLASH_ECCR_ECCC | 0x9UL);
}


} // namespace


int main() {
	TestCategory3SingleBankHasFourKbPages();
	TestOtherLayoutsHaveTwoKbPages();
	TestStartAndWaitErasePage();
	TestBlockingPageErase();
	TestStartRefusals();
	TestBusyFlagIsReadFromStatus();
	TestEccNmiHook();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapterG4: all checks passed\n");
	return 0;
}
