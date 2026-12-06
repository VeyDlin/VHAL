#define STM32F103xB
#include <VHAL.h>
#include <Stm32F1FlashSim.h>
#include <Adapter/Port/STM32/F1/FLASHAdapterF1.h>
#include <cstdio>


// Register-level cases of the F1 FLASH adapter on the model of Stm32F1FlashSim.h, for the medium density (STM32F103xB, 1 KB pages). The
// geometry comes from the flash-size register (RM0008 section 3.3.3). The erase sequence and its busy wait follow the HAL and the errata
// workaround of ES096 section 2.2.11. The refusals and the option bytes are checked on the model. A program is not run here: its store
// would go to the device address, which the host has no memory for, so the half-word refusals are the cases checked.


namespace {


int failureCount = 0;


void ExpectEqual(long long actual, long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestFlashAdapterF1.cpp:%d: %s is %lld, expected %lld\n", line, expression, actual, expected);
	}
}


#define F1_EQ(actual, expected) ExpectEqual(static_cast<long long>(actual), static_cast<long long>(expected), #actual, __LINE__)


constexpr uint32 Kb = 1024;
constexpr uint32 PageBytes = 1024;


void Bind(FLASHAdapterF1& adapter, uint32 flashKb) {
	FakeFlashSizeRegister = static_cast<uint16>(flashKb);
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = static_cast<uint32>(FLASH_BASE) + flashKb * Kb;
	adapter.SetParameters(parameters);
}


// A 128 KB part has 128 pages of 1 KB, and a 64 KB part has 64. Each page starts where the map says, and holds an address at each end.
void TestPageGeometry() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 128);
	F1_EQ(adapter.GetSectorSize(0), PageBytes);
	F1_EQ(adapter.GetSectorStart(1), FLASH_BASE + PageBytes);
	F1_EQ(adapter.GetSectorNumber(FLASH_BASE + PageBytes * 127), 127);
	F1_EQ(adapter.GetSectorNumber(FLASH_BASE + PageBytes * 127 + PageBytes - 1), 127);
	F1_EQ(adapter.GetSectorNumber(FLASH_BASE + 128 * Kb), FLASHAdapterF1::NoSector);
	F1_EQ(adapter.GetSectorNumber(FLASH_BASE - 1), FLASHAdapterF1::NoSector);
	F1_EQ(adapter.GetEraseTimeoutMs(0), 40);
	F1_EQ(adapter.GetEraseTimeoutMs(128), 0);
	F1_EQ(adapter.GetProgramUnitBytes(), 2);

	ResetFlashModel();
	FLASHAdapterF1 small;
	Bind(small, 64);
	F1_EQ(small.GetSectorNumber(FLASH_BASE + 64 * Kb - 1), 63);
	F1_EQ(small.GetSectorNumber(FLASH_BASE + 64 * Kb), FLASHAdapterF1::NoSector);
}


// A page erase is refused while the flash is locked, and nothing is started. A wrong key pair leaves it locked, and the right pair
// unlocks it. Then the page erase writes PER, the page address and STRT, and WaitOperation ends it.
void TestPageEraseSequence() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 128);

	F1_EQ(adapter.StartSectorErase(5), ResultStatus::accessError);
	F1_EQ(FakeFlashRegisters.CR.value & FLASH_CR_PER_Msk, 0);
	F1_EQ(FakeFlashOperation.startedCount, 0);

	F1_EQ(adapter.Unlock(1, 2), ResultStatus::accessError);
	F1_EQ(adapter.Unlock(), ResultStatus::ok);
	F1_EQ(FakeFlashRegisters.CR.value & FLASH_CR_LOCK_Msk, 0);

	F1_EQ(adapter.StartSectorErase(5), ResultStatus::ok);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_PER_Msk) != 0, 1);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_STRT_Msk) != 0, 1);
	F1_EQ(FakeFlashRegisters.AR, FLASH_BASE + 5 * PageBytes);
	F1_EQ(FakeFlashOperation.startedCount, 1);

	F1_EQ(adapter.WaitOperation(40), ResultStatus::ok);
	F1_EQ(FakeFlashOperation.completedPageErases, 1);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_PER_Msk) != 0, 0);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_STRT_Msk) != 0, 0);
	F1_EQ(adapter.GetStatus(), ResultStatus::ok);
	F1_EQ(adapter.WaitOperation(0), ResultStatus::ok);

	F1_EQ(adapter.Lock(), ResultStatus::ok);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_LOCK_Msk) != 0, 1);
	F1_EQ(adapter.StartSectorErase(6), ResultStatus::accessError);

	F1_EQ(adapter.Unlock(), ResultStatus::ok);
	F1_EQ(adapter.SectorErase(7), ResultStatus::ok);
	F1_EQ(FakeFlashRegisters.AR, FLASH_BASE + 7 * PageBytes);
	F1_EQ(FakeFlashOperation.completedPageErases, 2);

	uint8* inside = reinterpret_cast<uint8*>(static_cast<uintptr_t>(FLASH_BASE + 9 * PageBytes + 100));
	F1_EQ(adapter.PageErase(inside), ResultStatus::ok);
	F1_EQ(FakeFlashRegisters.AR, FLASH_BASE + 9 * PageBytes);
	F1_EQ(FakeFlashOperation.completedPageErases, 3);
}


// ES096 section 2.2.11: the busy flag is high one cycle after STRT, so the first read of SR after the start can show the bank idle. The
// adapter reads SR once after STRT, so the busy flag is seen as busy from the first read the caller makes.
void TestBusyFollowsStartAfterErratum() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 128);
	adapter.Unlock();

	F1_EQ(adapter.StartSectorErase(3), ResultStatus::ok);
	F1_EQ(adapter.IsOperationBusy(), true);
	F1_EQ(adapter.WaitOperation(40), ResultStatus::ok);
	F1_EQ(FakeFlashOperation.completedPageErases, 1);
	F1_EQ(adapter.IsOperationBusy(), false);
}


// A stuck busy flag ends the wait at its timeout, and the erase stays in flight: a second wait can still end it.
void TestStuckEraseTimesOutAndCanBeWaitedFor() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 128);
	adapter.Unlock();

	FakeFlashOperation.stuck = true;
	F1_EQ(adapter.StartSectorErase(4), ResultStatus::ok);
	F1_EQ(adapter.WaitOperation(5), ResultStatus::timeout);
	F1_EQ(adapter.IsOperationBusy(), true);
	F1_EQ(FakeFlashOperation.completedPageErases, 0);

	FakeFlashOperation.stuck = false;
	F1_EQ(adapter.WaitOperation(40), ResultStatus::ok);
	F1_EQ(FakeFlashOperation.completedPageErases, 1);
}


void TestMassErase() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 128);

	F1_EQ(adapter.MassErase(), ResultStatus::accessError);
	F1_EQ(FakeFlashOperation.startedCount, 0);

	adapter.Unlock();
	F1_EQ(adapter.MassErase(), ResultStatus::ok);
	F1_EQ(FakeFlashOperation.completedMassErases, 1);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_MER_Msk) != 0, 0);
}


// The status flags: a programming error reads as error, and ClearStatusFlags() clears the written bits only.
void TestStatusFlags() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 128);

	F1_EQ(adapter.GetStatus(), ResultStatus::ok);
	FakeFlashRegisters.SR.flags |= FLASH_SR_PGERR_Msk;
	F1_EQ(adapter.GetStatus(), ResultStatus::error);
	F1_EQ(adapter.ClearStatusFlags(), ResultStatus::ok);
	F1_EQ(adapter.GetStatus(), ResultStatus::ok);

	FakeFlashRegisters.SR.flags |= FLASH_SR_WRPRTERR_Msk;
	F1_EQ(adapter.GetStatus(), ResultStatus::error);
	adapter.ClearStatusFlags();
	F1_EQ(FakeFlashRegisters.SR.flags, 0);
}


// A locked part, a page the device does not have, a region that does not hold the page, and a half-word that is not aligned, odd in size,
// or outside the region are refused before the flash is touched. An empty write and a null data pointer are refused or ok without a store.
void TestRefusals() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 64);
	adapter.Unlock();
	F1_EQ(adapter.StartSectorErase(64), ResultStatus::invalidParameter);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_PER_Msk) != 0, 0);

	ResetFlashModel();
	FLASHAdapterF1 region;
	FLASHAdapterF1::Parameters parameters;
	parameters.startAddress = FLASH_BASE;
	parameters.endAddress = FLASH_BASE + 4 * Kb;
	region.SetParameters(parameters);
	region.Unlock();
	F1_EQ(region.StartSectorErase(5), ResultStatus::invalidParameter);

	ResetFlashModel();
	FLASHAdapterF1 locked;
	Bind(locked, 128);
	uint32* aligned = reinterpret_cast<uint32*>(static_cast<uintptr_t>(FLASH_BASE + 16));
	uint32 word = 0x12345678U;
	uint16 half = 0x1234;

	// The unaligned address, the odd size and the null pointer are refused before the lock is read, so they do not need an unlocked part.
	F1_EQ(locked.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(FLASH_BASE + 1)), &word, 4), ResultStatus::invalidParameter);
	F1_EQ(locked.WriteData(aligned, &word, 3), ResultStatus::invalidParameter);
	F1_EQ(locked.WriteData(aligned, nullptr, 4), ResultStatus::invalidParameter);
	F1_EQ(locked.WriteData(reinterpret_cast<uint32*>(static_cast<uintptr_t>(FLASH_BASE + 128 * Kb)), &word, 4), ResultStatus::invalidParameter);
	F1_EQ(locked.WriteData(aligned, &word, 0), ResultStatus::ok);
	F1_EQ(locked.Write(reinterpret_cast<uint16*>(static_cast<uintptr_t>(FLASH_BASE + 1)), half), ResultStatus::invalidParameter);

	// A whole half-word in the region of a locked part is refused by the lock, and nothing is stored.
	F1_EQ(locked.WriteData(aligned, &word, 4), ResultStatus::accessError);
	F1_EQ(locked.Write(reinterpret_cast<uint16*>(static_cast<uintptr_t>(FLASH_BASE + 16)), half), ResultStatus::accessError);
	F1_EQ(FakeFlashOperation.startedCount, 0);
}


// The option bytes: the OBR register gives the level the reset loaded, the write of WriteOptionBytes is not supported, and the level 2 of the
// F1 is not on the part. A write of the read-protection halfword needs the flash and the option bytes unlocked, and it runs the sequence of
// the HAL: unlock, erase, program with OPTPG set, lock.
void TestOptionBytes() {
	ResetFlashModel();
	FLASHAdapterF1 adapter;
	Bind(adapter, 128);

	FakeFlashRegisters.OBR = 0;
	F1_EQ(adapter.IsReadProtected(), false);
	F1_EQ(adapter.GetProtectionLevel() == FLASHAdapterF1::FlashProtectionLevel::Level0, true);
	F1_EQ(adapter.GetReadProtectionLevel(), RDP_KEY);

	FakeFlashRegisters.OBR = FLASH_OBR_RDPRT_Msk;
	F1_EQ(adapter.IsReadProtected(), true);
	F1_EQ(adapter.GetProtectionLevel() == FLASHAdapterF1::FlashProtectionLevel::Level1, true);
	F1_EQ(adapter.GetReadProtectionLevel(), 0x00);

	Result<uint32> optionStatus = adapter.ReadOptionBytes();
	F1_EQ(static_cast<bool>(optionStatus), true);
	F1_EQ(*optionStatus, FLASH_OBR_RDPRT_Msk);

	F1_EQ(adapter.WriteOptionBytes(0), ResultStatus::notSupported);
	F1_EQ(adapter.SetReadProtectionLevel(FLASHAdapterF1::FlashProtectionLevel::Level2), ResultStatus::notSupported);
	F1_EQ(adapter.SetReadProtectionLevel(FLASHAdapterF1::FlashProtectionLevel::Unknown), ResultStatus::invalidParameter);

	// The flash is locked after a reset, so the protection write is refused before the option bytes are touched.
	F1_EQ(adapter.SetReadProtectionLevel(FLASHAdapterF1::FlashProtectionLevel::Level0), ResultStatus::accessError);
	F1_EQ(FakeOptionBytes.RDP.ignoredWrites, 0);
	F1_EQ(FakeFlashOperation.startedCount, 0);

	F1_EQ(adapter.Unlock(), ResultStatus::ok);
	F1_EQ(adapter.IsOptionBytesLocked(), true);
	F1_EQ(adapter.UnlockOptionBytes(), ResultStatus::ok);
	F1_EQ(adapter.IsOptionBytesLocked(), false);

	F1_EQ(adapter.SetReadProtectionLevel(FLASHAdapterF1::FlashProtectionLevel::Level1), ResultStatus::ok);
	F1_EQ(FakeOptionBytes.RDP.value, 0x00);
	F1_EQ(FakeOptionBytes.RDP.ignoredWrites, 0);
	F1_EQ(FakeFlashOperation.completedOptionErases, 1);
	F1_EQ(adapter.IsOptionBytesLocked(), true);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_OPTPG_Msk) != 0, 0);
	F1_EQ((FakeFlashRegisters.CR.value & FLASH_CR_OPTER_Msk) != 0, 0);

	// The second change unlocks the option bytes again, as the sequence needs, and returns the part to level 0.
	F1_EQ(adapter.DisableReadProtection(), ResultStatus::ok);
	F1_EQ(FakeOptionBytes.RDP.value, RDP_KEY);
	F1_EQ(FakeOptionBytes.RDP.ignoredWrites, 0);
	F1_EQ(FakeFlashOperation.completedOptionErases, 2);
	F1_EQ(adapter.LockOptionBytes(), ResultStatus::ok);
	F1_EQ(adapter.IsOptionBytesLocked(), true);
}


} // namespace


int main() {
	TestPageGeometry();
	TestPageEraseSequence();
	TestBusyFollowsStartAfterErratum();
	TestStuckEraseTimesOutAndCanBeWaitedFor();
	TestMassErase();
	TestStatusFlags();
	TestRefusals();
	TestOptionBytes();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestFlashAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestFlashAdapterF1: all checks passed\n");
	return 0;
}
