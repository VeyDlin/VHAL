#include <Stm32F4FlashSim.h>
#include <VHAL.h>
#include <Adapter/Port/STM32/F4/FLASHAdapterF4.h>
#include <cstdint>
#include <cstdio>
#include <span>
#include <vector>


// Host tests of the F4 FLASH Deinitialization(). It clears the interrupt enables of the control register and locks it. The wait
// states and the caches in ACR stay as they are. The register model is in shim/Stm32F4FlashSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestFlashDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


constexpr uint32_t IdleStart = 0x20000000U;
constexpr uint32_t IdleEnd = 0x20000000U + 1024;
// A value of the wait states and cache bits, which the call must leave as it is.
constexpr uint32_t AcrValue = 0x00000305U;
constexpr uint32_t InterruptEnables = FLASH_CR_EOPIE | FLASH_CR_ERRIE;


// The part is unlocked and idle, with the wait states set.
void ResetCase() {
	FakeFlashRegisters = FLASH_TypeDef{};
	FakeFlashRegisters.ACR = AcrValue;
}


// Gives the port its supply and region. The region is not used by these cases.
void Bind(FLASHAdapterF4& flash) {
	FLASHAdapterF4::Parameters parameters;
	parameters.startAddress = IdleStart;
	parameters.endAddress = IdleEnd;
	parameters.supplyMv = 3300;
	flash.SetParameters(parameters);
}


// Every operation that returns a status, as the caller reaches it.
void ExpectAllOperationsRefused(FLASHAdapterF4& flash) {
	uint8 bytes[2] = { 0, 0 };
	uint16 halfWord = 0;
	uint32 word = 0;
	uint8 *pageAddress = bytes;

	EXPECT(flash.Unlock() == ResultStatus::noInit);
	EXPECT(flash.Lock() == ResultStatus::noInit);
	EXPECT(flash.Read(bytes, std::span<uint8>(bytes, 2)) == ResultStatus::noInit);
	EXPECT(flash.Write(&halfWord, 1) == ResultStatus::noInit);
	EXPECT(flash.WriteData(&word, bytes, 2) == ResultStatus::noInit);
	EXPECT(flash.PageErase(pageAddress) == ResultStatus::noInit);
	EXPECT(flash.SectorErase(0) == ResultStatus::noInit);
	EXPECT(flash.StartSectorErase(0) == ResultStatus::noInit);
	EXPECT(flash.WaitOperation(10) == ResultStatus::noInit);
	EXPECT(flash.MassErase() == ResultStatus::noInit);
	EXPECT(flash.GetStatus() == ResultStatus::noInit);
	EXPECT(flash.ClearStatusFlags() == ResultStatus::noInit);
	EXPECT(flash.ReadOptionBytes().IsErr());
	EXPECT(flash.ReadOptionBytes().Error() == ResultStatus::noInit);
	EXPECT(flash.WriteOptionBytes(0) == ResultStatus::noInit);
	EXPECT(flash.SetReadProtectionLevel(FLASHAdapterF4::FlashProtectionLevel::Level0) == ResultStatus::noInit);
	EXPECT(flash.DisableReadProtection() == ResultStatus::noInit);
	EXPECT(flash.UnlockOptionBytes() == ResultStatus::noInit);
	EXPECT(flash.LockOptionBytes() == ResultStatus::noInit);
}


// The call clears the interrupt enables, locks the control register, and leaves the wait states and the caches as they were.
void TestDeinitializationClearsEnablesAndLocksOnly() {
	ResetCase();
	FLASHAdapterF4 flash;
	Bind(flash);
	FakeFlashRegisters.CR |= InterruptEnables;

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR & InterruptEnables) == 0);
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_LOCK) != 0);
	EXPECT(FakeFlashRegisters.ACR == AcrValue);
}


// After Deinitialization() every operation that returns a status is refused.
void TestOperationsRefusedAfterDeinitialization() {
	ResetCase();
	FLASHAdapterF4 flash;
	Bind(flash);

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(flash);
}


// SetParameters() after the deinitialization brings the port back: the supply sets the parallelism again, and an erase starts.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetCase();
	FLASHAdapterF4 flash;
	Bind(flash);

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	Bind(flash);
	FakeFlashRegisters.CR &= ~FLASH_CR_LOCK;

	EXPECT(flash.StartSectorErase(0) == ResultStatus::ok);
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_SER) != 0);
}


// The before-hook runs first, the port's part runs, and the after-hook runs last and sees the control register locked.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	FLASHAdapterF4 flash;
	Bind(flash);
	std::vector<int> order;
	bool lockedAtAfter = false;

	flash.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	flash.afterPeripheryDeinitialization = [&order, &lockedAtAfter]() -> ResultStatus {
		order.push_back(3);
		lockedAtAfter = (FakeFlashRegisters.CR & FLASH_CR_LOCK) != 0;
		return ResultStatus::ok;
	};

	EXPECT(flash.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(lockedAtAfter);
}


// A failing before-hook changes nothing: the enables stay, the part is not locked, and the after-hook does not run.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	FLASHAdapterF4 flash;
	Bind(flash);
	int afterCalls = 0;

	FakeFlashRegisters.CR |= InterruptEnables;
	flash.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::error; };
	flash.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(flash.Deinitialization() == ResultStatus::error);
	EXPECT((FakeFlashRegisters.CR & InterruptEnables) == InterruptEnables);
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_LOCK) == 0);
	EXPECT(afterCalls == 0);
	EXPECT(flash.GetStatus() == ResultStatus::ok);
}


// A never-initialized port has nothing to turn off, so its destructor leaves the control register alone.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	FakeFlashRegisters.CR = InterruptEnables;
	{
		FLASHAdapterF4 flash;
	}
	EXPECT(FakeFlashRegisters.CR == InterruptEnables);
}


// An initialized port clears its enables and locks the control register when it goes out of scope.
void TestInitializedDestructorTurnsPortOff() {
	ResetCase();
	{
		FLASHAdapterF4 flash;
		Bind(flash);
		FakeFlashRegisters.CR |= InterruptEnables;
	}
	EXPECT((FakeFlashRegisters.CR & InterruptEnables) == 0);
	EXPECT((FakeFlashRegisters.CR & FLASH_CR_LOCK) != 0);
}


}


int main() {
	TestDeinitializationClearsEnablesAndLocksOnly();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestHooksRunAroundThePortPart();
	TestFailingBeforeHookChangesNothing();
	TestNeverInitializedDestructorDoesNothing();
	TestInitializedDestructorTurnsPortOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashDeinitializationF4: all checks passed\n");
	return 0;
}
