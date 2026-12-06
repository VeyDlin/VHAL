#include <Stm32G0FlashSim.h>
#include <Protocols/USB/.test/shim/VHAL.h>
#include <Adapter/Port/STM32/G0/FLASHAdapterG0.h>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <span>


// Register-level cases of the G0 FLASH adapter on the model of Stm32G0FlashSim.h: the 2 KB page geometry from FLASHSIZE, the start and
// wait of a page erase with the caches held off (RM0444 section 3.7 and 3.3), the page erase bound (DS12232 Table 44, tERASE 40.0 ms),
// the busy flag, the refusals, and the ECC NMI hook (RM0444 section 3.7.6).


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapterG0.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define G0_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32_t Kb = 1024;
constexpr uint32_t PageBytes = 2048;


// Resets the model to an idle, unlocked part with the given flash size in KB, and the caches on.
void ResetModel(uint32_t flashKb) {
	FakeFlashRegisters = MakeFlashRegisters();
	FakeFlashSizeRegister = flashKb;
	FakeFlashRegisters.ACR = FLASH_ACR_ICEN;
}


void Bind(FLASHAdapterG0& adapter, uint32_t flashKb) {
	FLASHAdapterG0::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = FLASH_BASE + flashKb * Kb;
	adapter.SetParameters(parameters);
}


// A 128 KB part has 64 pages of 2 KB, and a 64 KB part has 32. Each page starts where the map says, and holds an address at each end.
void TestPageGeometry() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);
	G0_EQ(adapter.GetSectorSize(0), PageBytes);
	G0_EQ(adapter.GetSectorStart(1), FLASH_BASE + PageBytes);
	G0_EQ(adapter.GetSectorNumber(FLASH_BASE + PageBytes * 63), 63);
	G0_EQ(adapter.GetSectorNumber(FLASH_BASE + PageBytes * 63 + PageBytes - 1), 63);
	G0_EQ(adapter.GetSectorNumber(FLASH_BASE + 128 * Kb), FLASHAdapterG0::NoSector);
	G0_EQ(adapter.GetEraseTimeoutMs(0), 40);
	G0_EQ(adapter.GetEraseTimeoutMs(64), 0);

	ResetModel(64);
	FLASHAdapterG0 small;
	Bind(small, 64);
	G0_EQ(small.GetSectorNumber(FLASH_BASE + 64 * Kb - 1), 31);
	G0_EQ(small.GetSectorNumber(FLASH_BASE + 64 * Kb), FLASHAdapterG0::NoSector);
}


// The page erase starts with the page in PNB and PER and STRT set, the caches held off, and the wait ends it: PER clears and the
// caches come back.
void TestStartAndWaitPageErase() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);

	G0_EQ(adapter.StartSectorErase(5), ResultStatus::ok);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_PER_Msk) != 0, 1);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_PNB_Msk) >> FLASH_CR_PNB_Pos, 5);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_STRT_Msk) != 0, 1);
	G0_EQ(FakeFlashRegisters.ACR & FLASH_ACR_ICEN_Msk, 0);

	G0_EQ(adapter.WaitOperation(40), ResultStatus::ok);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_PER_Msk) != 0, 0);
	G0_EQ(FakeFlashRegisters.ACR & FLASH_ACR_ICEN_Msk, FLASH_ACR_ICEN_Msk);
}


// The blocking page erase is a start and a wait, and it finds the page of the address.
void TestBlockingPageErase() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);

	uint8_t* page = reinterpret_cast<uint8_t*>(static_cast<uintptr_t>(FLASH_BASE + PageBytes * 9 + 100));
	G0_EQ(adapter.PageErase(page), ResultStatus::ok);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_PER_Msk) != 0, 0);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_PNB_Msk) >> FLASH_CR_PNB_Pos, 9);
}


// A page the device does not have, a locked part, and a region that does not hold the page are refused before the flash is touched.
void TestRefusals() {
	ResetModel(64);
	FLASHAdapterG0 adapter;
	Bind(adapter, 64);
	G0_EQ(adapter.StartSectorErase(32), ResultStatus::invalidParameter);
	G0_EQ(FakeFlashRegisters.CR & FLASH_CR_PER_Msk, 0);

	ResetModel(128);
	FLASHAdapterG0 locked;
	Bind(locked, 128);
	FakeFlashRegisters.CR = FLASH_CR_LOCK_Msk;
	G0_EQ(locked.StartSectorErase(0), ResultStatus::accessError);
	G0_EQ(FakeFlashRegisters.CR & FLASH_CR_PER_Msk, 0);
}


// The busy flag is read from SR, and the BSY1 bit is what the wait looks at.
void TestBusyFlagIsReadFromStatus() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);
	G0_EQ(adapter.IsOperationBusy(), false);
	FakeFlashRegisters.SR.value = FLASH_SR_BSY1_Msk;
	G0_EQ(adapter.IsOperationBusy(), true);
	FakeFlashRegisters.SR.value = 0;
}


// The NMI hook: a double error (ECCD) is handled and its flag cleared, and the address field stays. A corrected error alone is not
// the hook's and is left alone.
void TestEccNmiHook() {
	ResetModel(128);
	G0_EQ(FLASHAdapterG0::HandleNmi(), false);

	FakeFlashRegisters.ECCR.value = FLASH_ECCR_ECCD_Msk | 0x1234UL;
	G0_EQ(FLASHAdapterG0::HandleNmi(), true);
	G0_EQ(FakeFlashRegisters.ECCR.value, 0x1234);

	FakeFlashRegisters.ECCR.value = FLASH_ECCR_ECCC_Msk | 0x9UL;
	G0_EQ(FLASHAdapterG0::HandleNmi(), false);
	G0_EQ(FakeFlashRegisters.ECCR.value, FLASH_ECCR_ECCC_Msk | 0x9UL);
}


// The deinitialization ends the erase in flight, which restores the caches that the erase held off, and locks the control register.
// The wait states and the caches are left exactly as they were: ACR is compared word for word. The port has no LL_FLASH_DeInit.
void TestDeinitializationKeepsWaitStatesAndCaches() {
	ResetModel(128);
	FakeFlashRegisters.ACR = FLASH_ACR_ICEN | (2U << FLASH_ACR_LATENCY_Pos);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);
	uint32_t acrBefore = FakeFlashRegisters.ACR;

	G0_EQ(adapter.StartSectorErase(5), ResultStatus::ok);
	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);

	G0_EQ(FakeFlashRegisters.ACR, acrBefore);
	G0_EQ(FakeFlashRegisters.CR & FLASH_CR_PER_Msk, 0);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_LOCK_Msk) != 0, 1);
}


// A failing before-hook changes nothing: the erase keeps running, the control register stays unlocked and the adapter stays initialized.
void TestBeforeHookFailureChangesNothing() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);
	G0_EQ(adapter.StartSectorErase(5), ResultStatus::ok);

	adapter.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};

	G0_EQ(adapter.Deinitialization(), ResultStatus::error);
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_PER_Msk) != 0, 1);
	G0_EQ(FakeFlashRegisters.CR & FLASH_CR_LOCK_Msk, 0);
	G0_EQ(adapter.GetStatus(), ResultStatus::ok);
}


// The before-hook runs while the erase is still going, and the after-hook runs once the control register is locked.
void TestHooksRunAroundTheDeinitialization() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);
	G0_EQ(adapter.StartSectorErase(5), ResultStatus::ok);

	bool eraseRunningInBeforeHook = false;
	bool lockedInAfterHook = false;
	adapter.beforePeripheryDeinitialization = [&eraseRunningInBeforeHook]() -> ResultStatus {
		eraseRunningInBeforeHook = (FakeFlashRegisters.CR & FLASH_CR_PER_Msk) != 0;
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&lockedInAfterHook]() -> ResultStatus {
		lockedInAfterHook = (FakeFlashRegisters.CR & FLASH_CR_LOCK_Msk) != 0;
		return ResultStatus::ok;
	};

	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);
	G0_EQ(eraseRunningInBeforeHook, 1);
	G0_EQ(lockedInAfterHook, 1);
	G0_EQ(adapter.GetStatus(), ResultStatus::noInit);
}


// After Deinitialization(), every operation that returns a status is refused with noInit before it touches the model.
void TestOperationsRefusedAfterDeinitialization() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);
	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);

	std::span<uint8> noBytes;
	G0_EQ(adapter.Unlock(0, 0), ResultStatus::noInit);
	G0_EQ(adapter.Lock(), ResultStatus::noInit);
	G0_EQ(adapter.Read(nullptr, noBytes), ResultStatus::noInit);
	G0_EQ(adapter.WriteData(nullptr, nullptr, 0), ResultStatus::noInit);
	G0_EQ(adapter.Write(nullptr, 0), ResultStatus::noInit);
	G0_EQ(adapter.PageErase(nullptr), ResultStatus::noInit);
	G0_EQ(adapter.SectorErase(FLASHAdapterG0::NoSector), ResultStatus::noInit);
	G0_EQ(adapter.StartSectorErase(FLASHAdapterG0::NoSector), ResultStatus::noInit);
	G0_EQ(adapter.WaitOperation(0), ResultStatus::noInit);
	G0_EQ(adapter.MassErase(), ResultStatus::noInit);
	G0_EQ(adapter.GetStatus(), ResultStatus::noInit);
	G0_EQ(adapter.ClearStatusFlags(), ResultStatus::noInit);
	G0_EQ(adapter.ReadOptionBytes().IsErr(), 1);
	G0_EQ(adapter.WriteOptionBytes(0), ResultStatus::noInit);
	G0_EQ(adapter.SetReadProtectionLevel(FLASHAdapterG0::FlashProtectionLevel::Level0), ResultStatus::noInit);
	G0_EQ(adapter.DisableReadProtection(), ResultStatus::noInit);
	G0_EQ(adapter.UnlockOptionBytes(), ResultStatus::noInit);
	G0_EQ(adapter.LockOptionBytes(), ResultStatus::noInit);
	G0_EQ(adapter.LaunchOptionBytes(), ResultStatus::noInit);
}


// SetParameters() after Deinitialization() sets the state again, and the operations work. The model's LOCK is cleared here
// by hand, standing in for Unlock(), which the register model does not implement.
void TestSetParametersRestoresOperations() {
	ResetModel(128);
	FLASHAdapterG0 adapter;
	Bind(adapter, 128);
	G0_EQ(adapter.Deinitialization(), ResultStatus::ok);

	FLASHAdapterG0::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = FLASH_BASE + 128 * Kb;
	G0_EQ(adapter.SetParameters(parameters), ResultStatus::ok);

	FakeFlashRegisters.CR = 0;
	G0_EQ(adapter.GetStatus(), ResultStatus::ok);
	G0_EQ(adapter.StartSectorErase(5), ResultStatus::ok);
	G0_EQ(adapter.WaitOperation(40), ResultStatus::ok);
}


// The destructor turns an initialized adapter off, which locks the control register. A never-initialized adapter's destructor does nothing.
void TestDestructorDeinitializesOnlyAnInitializedAdapter() {
	ResetModel(128);
	{
		FLASHAdapterG0 adapter;
		Bind(adapter, 128);
	}
	G0_EQ((FakeFlashRegisters.CR & FLASH_CR_LOCK_Msk) != 0, 1);

	ResetModel(128);
	{
		FLASHAdapterG0 adapter;
	}
	G0_EQ(FakeFlashRegisters.CR & FLASH_CR_LOCK_Msk, 0);
}


} // namespace


int main() {
	TestPageGeometry();
	TestStartAndWaitPageErase();
	TestBlockingPageErase();
	TestRefusals();
	TestBusyFlagIsReadFromStatus();
	TestEccNmiHook();
	TestDeinitializationKeepsWaitStatesAndCaches();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunAroundTheDeinitialization();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorDeinitializesOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapterG0: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapterG0: all checks passed\n");
	return 0;
}
