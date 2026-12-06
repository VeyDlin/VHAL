#define STM32F103xB
#include <VHAL.h>
#include <Stm32F1FlashSim.h>
#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>
#include <cstdio>


// Host tests of the F1 FLASH Deinitialization() on the model of Stm32F1FlashSim.h (medium density, 1 KB pages). The call locks the
// control register and ends an erase that this adapter started, once the flash is idle. It writes neither the wait states (ACR)
// nor the caches, and the flash has no interrupt to disable on this part.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestFlashDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashDeinitializationF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


constexpr uint32 Kb = 1024;


// The 64 KB part of the medium density, with the region of the whole flash, and the control register unlocked by the keys.
void BindAndUnlock(FLASHAdapterF1& adapter) {
	ResetFlashModel();
	FakeFlashSizeRegister = 64;
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = static_cast<uint32>(FLASH_BASE) + 64 * Kb;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(adapter.Unlock() == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_LOCK) == 0);
}


// The call locks the control register and keeps the wait states and the caches exactly as they were.
void TestDeinitializationLocksControlAndKeepsWaitStates() {
	FLASHAdapterF1 adapter(FLASH);
	BindAndUnlock(adapter);
	FakeFlashRegisters.ACR = 0x00000032U;
	uint32 acrBefore = FakeFlashRegisters.ACR;

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_LOCK) != 0);
	EXPECT_EQ(FakeFlashRegisters.ACR, acrBefore);
}


// An operation that is still running is not stopped: the call returns busy and the control register stays as it was.
void TestBusyOperationLeavesEverythingAsItWas() {
	FLASHAdapterF1 adapter(FLASH);
	BindAndUnlock(adapter);
	FakeFlashOperation.stuck = true;
	EXPECT(adapter.StartSectorErase(3) == ResultStatus::ok);
	uint32 crBefore = FakeFlashRegisters.CR.value;

	EXPECT(adapter.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(FakeFlashRegisters.CR.value, crBefore);
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_LOCK) == 0);

	FakeFlashOperation.stuck = false;
	EXPECT(adapter.WaitOperation(100) == ResultStatus::ok);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_LOCK) != 0);
}


// An erase this adapter started and that has ended, but was not waited for, has its PER bit cleared by the call.
void TestFinishedOwnEraseIsEndedAndControlLocked() {
	FLASHAdapterF1 adapter(FLASH);
	BindAndUnlock(adapter);
	EXPECT(adapter.StartSectorErase(3) == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_PER) != 0);

	int polls = 0;
	while (adapter.IsOperationBusy() && polls < 100) {
		polls++;
	}
	EXPECT(!adapter.IsOperationBusy());

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_PER) == 0);
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_LOCK) != 0);
}


// The before-hook runs first, and a failing one stops the call with the control register unchanged. The after-hook sees the lock.
void TestHooksRunInOrderAndFailingBeforeChangesNothing() {
	FLASHAdapterF1 adapter(FLASH);
	BindAndUnlock(adapter);

	int beforeCount = 0;
	int afterCount = 0;
	bool lockedInAfter = false;
	ResultStatus beforeResult = ResultStatus::error;

	adapter.beforePeripheryDeinitialization = [&beforeCount, &beforeResult]() -> ResultStatus {
		beforeCount++;
		return beforeResult;
	};
	adapter.afterPeripheryDeinitialization = [&afterCount, &lockedInAfter]() -> ResultStatus {
		afterCount++;
		lockedInAfter = (FakeFlashRegisters.CR.value & FLASH_CR_LOCK) != 0;
		return ResultStatus::ok;
	};

	uint32 crBefore = FakeFlashRegisters.CR.value;
	EXPECT(adapter.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(beforeCount, 1);
	EXPECT_EQ(afterCount, 0);
	EXPECT_EQ(FakeFlashRegisters.CR.value, crBefore);

	beforeResult = ResultStatus::ok;
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(beforeCount, 2);
	EXPECT_EQ(afterCount, 1);
	EXPECT(lockedInAfter);
}


// After the call every operation that returns a status returns noInit, and none of them touches the flash.
void TestOperationsReturnNoInitAfterDeinitialization() {
	FLASHAdapterF1 adapter(FLASH);
	BindAndUnlock(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	uint32 crBefore = FakeFlashRegisters.CR.value;
	uint32 keyWritesBefore = FakeFlashRegisters.CR.droppedWrites;
	uint8 buffer[4] = {};
	uint16 halfWord = 0xA5A5U;
	uint32 word = 0x12345678U;
	const uint8 *flashStart = reinterpret_cast<const uint8 *>(static_cast<uintptr_t>(FLASH_BASE));

	EXPECT(adapter.Unlock() == ResultStatus::noInit);
	EXPECT(adapter.Lock() == ResultStatus::noInit);
	EXPECT(adapter.Read(flashStart, std::span<uint8>(buffer, 4)) == ResultStatus::noInit);
	EXPECT(adapter.WriteData(reinterpret_cast<uint32 *>(static_cast<uintptr_t>(FLASH_BASE)), &word, sizeof(word)) == ResultStatus::noInit);
	EXPECT(adapter.Write(reinterpret_cast<uint16 *>(static_cast<uintptr_t>(FLASH_BASE)), halfWord) == ResultStatus::noInit);
	EXPECT(adapter.PageErase(reinterpret_cast<uint8 *>(static_cast<uintptr_t>(FLASH_BASE))) == ResultStatus::noInit);
	EXPECT(adapter.SectorErase(3) == ResultStatus::noInit);
	EXPECT(adapter.StartSectorErase(3) == ResultStatus::noInit);
	EXPECT(adapter.WaitOperation(10) == ResultStatus::noInit);
	EXPECT(adapter.MassErase() == ResultStatus::noInit);
	EXPECT(adapter.GetStatus() == ResultStatus::noInit);
	EXPECT(adapter.ClearStatusFlags() == ResultStatus::noInit);
	EXPECT(adapter.ReadOptionBytes().Error() == ResultStatus::noInit);
	EXPECT(adapter.WriteOptionBytes(0) == ResultStatus::noInit);
	EXPECT(adapter.SetReadProtectionLevel(FLASHAdapterF1::FlashProtectionLevel::Level0) == ResultStatus::noInit);
	EXPECT(adapter.DisableReadProtection() == ResultStatus::noInit);
	EXPECT(adapter.UnlockOptionBytes() == ResultStatus::noInit);
	EXPECT(adapter.LockOptionBytes() == ResultStatus::noInit);

	EXPECT_EQ(FakeFlashRegisters.CR.value, crBefore);
	EXPECT_EQ(FakeFlashRegisters.CR.droppedWrites, keyWritesBefore);
	EXPECT_EQ(FakeFlashOperation.startedCount, 0);
}


// SetParameters() brings the adapter back, and Unlock() opens the control register again.
void TestSetParametersRestoresOperations() {
	FLASHAdapterF1 adapter(FLASH);
	BindAndUnlock(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = static_cast<uint32>(FLASH_BASE) + 64 * Kb;
	EXPECT(adapter.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(adapter.Unlock() == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_LOCK) == 0);
	EXPECT(adapter.StartSectorErase(3) == ResultStatus::ok);
}


// The destructor of an initialized adapter locks the control register. A never-initialized adapter leaves it as it is.
void TestDestructorDeinitializesOnlyInitializedAdapter() {
	{
		FLASHAdapterF1 adapter(FLASH);
		BindAndUnlock(adapter);
	}
	EXPECT((FakeFlashRegisters.CR.value & FLASH_CR_LOCK) != 0);

	ResetFlashModel();
	FakeFlashRegisters.CR.value = 0;
	{
		FLASHAdapterF1 neverInitialized(FLASH);
	}
	EXPECT_EQ(FakeFlashRegisters.CR.value, 0);
}


}


int main() {
	TestDeinitializationLocksControlAndKeepsWaitStates();
	TestBusyOperationLeavesEverythingAsItWas();
	TestFinishedOwnEraseIsEndedAndControlLocked();
	TestHooksRunInOrderAndFailingBeforeChangesNothing();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorDeinitializesOnlyInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashDeinitializationF1: all checks passed\n");
	return 0;
}
