#include <Stm32G4FlashSim.h>
#include <VHAL.h>
#include <Adapter/Port/STM32/G4/FLASHAdapterG4.h>
#include <cstdio>
#include <span>
#include <vector>


// Host tests of the G4 FLASH adapter's Deinitialization(). The flash interface has no clock or reset that the adapter owns, so the
// deinitialization ends the erase in flight, turns off the adapter's own interrupt enables and locks FLASH_CR. The wait states
// (ACR.LATENCY) and the caches (ACR.ICEN and DCEN) belong to the BSP and to the core, so they come out as they went in. The register
// model is in shim/Stm32G4FlashSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestFlashDeinitializationG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class FlashStateProbe: public FLASHAdapterG4 {
public:
	FlashStateProbe(): FLASHAdapterG4() { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


constexpr uint32 Kb = 1024;
constexpr uint32 FlashBase = static_cast<uint32>(FLASH_BASE);
constexpr uint32 RegionBytes = 512 * Kb;
constexpr uint32 WaitStatesValue = FLASH_ACR_LATENCY_4WS;
constexpr uint32 CacheBits = FLASH_ACR_ICEN | FLASH_ACR_DCEN;
constexpr uint32 InterruptEnableBits = FLASH_CR_EOPIE | FLASH_CR_ERRIE;


// A category 3 part of 512 KB in single-bank mode, unlocked, with the BSP's wait states and both caches on.
void ResetCase() {
	FakeFlashRegisters = FLASH_TypeDef{};
	FakeDbgmcu.IDCODE = 0x469;
	FakeFlashSizeRegister = 512;
	FakeFlashRegisters.ACR = WaitStatesValue | CacheBits;
	FakeFlashRegisters.CR = 0;
}


void Bind(FlashStateProbe& flash) {
	FLASHAdapterG4::Parameters parameters;
	parameters.startAddress = FlashBase;
	parameters.endAddress = FlashBase + RegionBytes;
	EXPECT(flash.SetParameters(parameters) == ResultStatus::ok);
}


// The address of the flash's first page. PageErase() only maps it to a sector number, so no case below dereferences it.
uint8* FlashAddress() {
	return reinterpret_cast<uint8*>(static_cast<uintptr_t>(FlashBase));
}


// The wait states and both cache enables are kept, whether the caches are on or off, and the flash is locked afterwards.
void TestWaitStatesAndCachesAreUntouched() {
	ResetCase();
	FlashStateProbe flash;
	Bind(flash);
	uint32 acrBefore = FakeFlashRegisters.ACR;

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	EXPECT(FakeFlashRegisters.ACR == acrBefore);
	EXPECT((FakeFlashRegisters.ACR & FLASH_ACR_LATENCY) == WaitStatesValue);
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_LOCK) != 0);
	EXPECT(flash.State() == IAdapter::PeripheryState::deinitialized);

	ResetCase();
	FakeFlashRegisters.ACR = WaitStatesValue | FLASH_ACR_ICEN;
	FlashStateProbe instructionOnly;
	Bind(instructionOnly);
	acrBefore = FakeFlashRegisters.ACR;

	EXPECT(instructionOnly.Deinitialization() == ResultStatus::ok);
	EXPECT(FakeFlashRegisters.ACR == acrBefore);
}


// The adapter's interrupt enables are cleared and the control register is locked. Nothing else in CR changes.
void TestInterruptEnablesOffAndControlRegisterLocked() {
	ResetCase();
	FlashStateProbe flash;
	Bind(flash);
	FakeFlashRegisters.CR |= InterruptEnableBits;

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR & InterruptEnableBits) == 0);
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_LOCK) != 0);
}


// An erase started and not yet waited for ends in the deinitialization, and the caches it had switched off come back on.
void TestEraseInFlightEndsAndRestoresCaches() {
	ResetCase();
	FlashStateProbe flash;
	Bind(flash);
	uint32 acrBefore = FakeFlashRegisters.ACR;

	EXPECT(flash.StartSectorErase(5) == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.ACR & CacheBits) == 0);

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_PER) == 0);
	EXPECT(FakeFlashRegisters.ACR == acrBefore);
	EXPECT(flash.State() == IAdapter::PeripheryState::deinitialized);
}


// An erase that does not end within its bound makes the deinitialization time out: the state stays, the after-hook does not run,
// and the caches stay off until the erase ends. A second call, once the flag is clear, finishes the job.
void TestBusyEraseTimesOutAndKeepsState() {
	ResetCase();
	FlashStateProbe flash;
	Bind(flash);
	uint32 acrBefore = FakeFlashRegisters.ACR;
	int afterCalls = 0;
	flash.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(flash.StartSectorErase(5) == ResultStatus::ok);
	FakeFlashRegisters.SR.value = FLASH_SR_BSY;

	EXPECT(flash.Deinitialization() == ResultStatus::timeout);
	EXPECT(afterCalls == 0);
	EXPECT(flash.State() == IAdapter::PeripheryState::initialized);
	EXPECT((FakeFlashRegisters.ACR & CacheBits) == 0);

	FakeFlashRegisters.SR.value = 0;
	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	EXPECT(afterCalls == 1);
	EXPECT(FakeFlashRegisters.ACR == acrBefore);
}


// After the call every operation that returns a status returns noInit, and none of them touches the registers. A following
// SetParameters() brings the flash back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	FlashStateProbe flash;
	Bind(flash);
	EXPECT(flash.Deinitialization() == ResultStatus::ok);

	uint32 crBefore = FakeFlashRegisters.CR;
	uint32 acrBefore = FakeFlashRegisters.ACR;
	uint32 optrBefore = FakeFlashRegisters.OPTR;
	uint32 sizeBefore = FakeFlashSizeRegister;
	uint8 buffer[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
	uint32 word[2] = { 0, 0 };
	uint16 halfWord = 0;

	EXPECT(flash.Unlock() == ResultStatus::noInit);
	EXPECT(flash.Lock() == ResultStatus::noInit);
	EXPECT(flash.Read(buffer, std::span<uint8>(buffer)) == ResultStatus::noInit);
	EXPECT(flash.WriteData(word, word, sizeof(word)) == ResultStatus::noInit);
	EXPECT(flash.Write(&halfWord, 0x1234) == ResultStatus::noInit);
	EXPECT(flash.PageErase(FlashAddress()) == ResultStatus::noInit);
	EXPECT(flash.SectorErase(5) == ResultStatus::noInit);
	EXPECT(flash.StartSectorErase(5) == ResultStatus::noInit);
	EXPECT(flash.WaitOperation(1) == ResultStatus::noInit);
	EXPECT(flash.MassErase() == ResultStatus::noInit);
	EXPECT(flash.GetStatus() == ResultStatus::noInit);
	EXPECT(flash.ClearStatusFlags() == ResultStatus::noInit);
	EXPECT(flash.ReadOptionBytes().IsErr());
	EXPECT(flash.ReadOptionBytes().Error() == ResultStatus::noInit);
	EXPECT(flash.WriteOptionBytes(optrBefore) == ResultStatus::noInit);
	EXPECT(flash.SetReadProtectionLevel(FLASHAdapterG4::FlashProtectionLevel::Level0) == ResultStatus::noInit);
	EXPECT(flash.DisableReadProtection() == ResultStatus::noInit);
	EXPECT(flash.UnlockOptionBytes() == ResultStatus::noInit);
	EXPECT(flash.LockOptionBytes() == ResultStatus::noInit);
	EXPECT(flash.LaunchOptionBytes() == ResultStatus::noInit);

	EXPECT(FakeFlashRegisters.CR == crBefore);
	EXPECT(FakeFlashRegisters.ACR == acrBefore);
	EXPECT(FakeFlashRegisters.OPTR == optrBefore);
	EXPECT(FakeFlashSizeRegister == sizeBefore);

	Bind(flash);
	EXPECT(flash.State() == IAdapter::PeripheryState::initialized);
	EXPECT(flash.GetStatus() == ResultStatus::ok);
	EXPECT(flash.ReadOptionBytes().IsOk());
}


// The hooks run in order around the part's work. A failing before-hook changes nothing: the registers stay, and the state stays.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetCase();
	FlashStateProbe flash;
	Bind(flash);

	std::vector<int> order;
	flash.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	flash.afterPeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(3);
		return ResultStatus::ok;
	};

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);

	ResetCase();
	FlashStateProbe other;
	Bind(other);
	uint32 crBefore = FakeFlashRegisters.CR;
	uint32 acrBefore = FakeFlashRegisters.ACR;
	other.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	EXPECT(other.Deinitialization() == ResultStatus::busy);
	EXPECT(FakeFlashRegisters.CR == crBefore);
	EXPECT(FakeFlashRegisters.ACR == acrBefore);
	EXPECT(other.State() == IAdapter::PeripheryState::initialized);
}


// A never-initialized adapter's destructor leaves the flash alone. An initialized adapter's destructor locks the control register
// and keeps the wait states and the caches.
void TestDestructorDeinitializesInitializedAdapterOnly() {
	ResetCase();
	{
		FlashStateProbe never;
	}
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_LOCK) == 0);

	uint32 acrBefore = FakeFlashRegisters.ACR;
	{
		FlashStateProbe initialized;
		Bind(initialized);
	}
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_LOCK) != 0);
	EXPECT(FakeFlashRegisters.ACR == acrBefore);
}


}


int main() {
	TestWaitStatesAndCachesAreUntouched();
	TestInterruptEnablesOffAndControlRegisterLocked();
	TestEraseInFlightEndsAndRestoresCaches();
	TestBusyEraseTimesOutAndKeepsState();
	TestOperationsRefusedUntilSetParameters();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestDestructorDeinitializesInitializedAdapterOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashDeinitializationG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashDeinitializationG4: all checks passed\n");
	return 0;
}
