#define STM32F103xG
#include <VHAL.h>
#include <Stm32F1FlashSim.h>
#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>
#include <cstdio>


// Register-level cases of the F1 FLASH adapter on the XL density (STM32F103xG): 2 KB pages, and a second bank with its own registers
// (KEYR2, SR2, CR2, AR2, RM0008 table 8). Bank 1 is the first 512 KB, and bank 2 is the rest of the device, as FLASH_BANK1_END gives it. The
// model is the second register set of stm32f103xg.h. Each case checks which bank's registers the adapter writes.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapterF1Xl.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define XL_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 Kb = 1024;
constexpr uint32 PageBytes = 2048;
constexpr uint32 BankOneBytes = 512 * Kb;


void Bind(FLASHAdapterF1& adapter, uint32 flashKb) {
	FakeFlashSizeRegister = static_cast<uint16>(flashKb);
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = static_cast<uint32>(FLASH_BASE) + flashKb * Kb;
	adapter.SetParameters(parameters);
}


void TestPagesAcrossBothBanks() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 1024);
	XL_EQ(adapter.GetSectorSize(0), PageBytes);
	XL_EQ(adapter.GetSectorNumber(FLASH_BASE + BankOneBytes - 1), 255);
	XL_EQ(adapter.GetSectorNumber(FLASH_BASE + BankOneBytes), 256);
	XL_EQ(adapter.GetSectorStart(256), FLASH_BASE + BankOneBytes);
	XL_EQ(adapter.GetSectorNumber(FLASH_BASE + 1024 * Kb - 1), 511);
	XL_EQ(adapter.GetSectorNumber(FLASH_BASE + 1024 * Kb), FLASHAdapterF1::NoSector);
}


// Both banks are locked after a reset, and the unlock sends the keys to KEYR and KEYR2. A page in bank 2 is refused while bank 2 is locked.
void TestUnlockReachesBothBanks() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 1024);

	XL_EQ(adapter.StartSectorErase(300), ResultStatus::accessError);
	XL_EQ(FakeFlashRegisters.CR2.value & FLASH_CR2_LOCK_Msk, FLASH_CR2_LOCK_Msk);

	XL_EQ(adapter.Unlock(), ResultStatus::ok);
	XL_EQ(FakeFlashRegisters.CR.value & FLASH_CR_LOCK_Msk, 0);
	XL_EQ(FakeFlashRegisters.CR2.value & FLASH_CR2_LOCK_Msk, 0);
}


// A page in bank 2 starts its erase in CR2 with the page address in AR2, and bank 1 keeps its own registers untouched.
void TestBankTwoErase() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 1024);
	adapter.Unlock();

	XL_EQ(adapter.StartSectorErase(300), ResultStatus::ok);
	XL_EQ(FakeFlashRegisters.CR2.value & FLASH_CR_PER_Msk, FLASH_CR_PER_Msk);
	XL_EQ(FakeFlashRegisters.CR2.value & FLASH_CR_STRT_Msk, FLASH_CR_STRT_Msk);
	XL_EQ(FakeFlashRegisters.CR.value & FLASH_CR_PER_Msk, 0);
	XL_EQ(FakeFlashRegisters.AR2, FLASH_BASE + 300 * PageBytes);
	XL_EQ(FakeFlashRegisters.AR, 0);
	XL_EQ(adapter.IsOperationBusy(), true);

	XL_EQ(adapter.WaitOperation(40), ResultStatus::ok);
	XL_EQ(FakeFlashOperation.completedPageErases, 1);
	XL_EQ(FakeFlashRegisters.CR2.value & FLASH_CR_PER_Msk, 0);
	XL_EQ(FakeFlashRegisters.CR2.value & FLASH_CR_STRT_Msk, 0);
	XL_EQ(adapter.ClearStatusFlags(), ResultStatus::ok);
	XL_EQ(adapter.GetStatus(), ResultStatus::ok);

	// A page in bank 1 goes through CR and AR.
	XL_EQ(adapter.SectorErase(5), ResultStatus::ok);
	XL_EQ(FakeFlashRegisters.AR, FLASH_BASE + 5 * PageBytes);
	XL_EQ(FakeFlashOperation.completedPageErases, 2);
}


// A status error of bank 2 is reported by GetStatus(), and ClearStatusFlags() clears it in SR2.
void TestBankTwoStatus() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 1024);

	FakeFlashRegisters.SR2.flags |= FLASH_SR2_PGERR_Msk;
	XL_EQ(adapter.GetStatus(), ResultStatus::error);
	XL_EQ(adapter.ClearStatusFlags(), ResultStatus::ok);
	XL_EQ(FakeFlashRegisters.SR2.flags, 0);
	XL_EQ(adapter.GetStatus(), ResultStatus::ok);
}


// Mass erase runs on both banks, one after the other, and each one clears its own MER bit.
void TestMassEraseBothBanks() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 1024);
	adapter.Unlock();

	XL_EQ(adapter.MassErase(), ResultStatus::ok);
	XL_EQ(FakeFlashOperation.completedMassErases, 2);
	XL_EQ(FakeFlashRegisters.CR.value & FLASH_CR_MER_Msk, 0);
	XL_EQ(FakeFlashRegisters.CR2.value & FLASH_CR_MER_Msk, 0);
}


} // namespace


int main() {
	TestPagesAcrossBothBanks();
	TestUnlockReachesBothBanks();
	TestBankTwoErase();
	TestBankTwoStatus();
	TestMassEraseBothBanks();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapterF1Xl: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapterF1Xl: all checks passed\n");
	return 0;
}
