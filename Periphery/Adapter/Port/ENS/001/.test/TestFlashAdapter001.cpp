#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/FLASHAdapter001.h>


namespace {


void ResetRegisters() {
	simMtp = {};
}


// The default keys unlock the controller: the first key goes to the key register.
void TestDefaultUnlockIsAccepted() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);

	VHAL_CHECK(flash.Unlock() == ResultStatus::ok);
	VHAL_CHECK_EQ(simMtp.MTP_KEYR, FLASHAdapter001::UnlockKey);
}


// The part has one key register. A second key has nowhere to go, so the unlock is refused with a status before any register is
// written, and the controller stays locked.
void TestSecondKeyIsRefused() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);

	VHAL_CHECK(flash.Unlock(FLASHAdapter001::UnlockKey, 0x12345678) == ResultStatus::notSupported);
	VHAL_CHECK_EQ(simMtp.MTP_KEYR, 0);
	VHAL_CHECK_EQ(simMtp.MTP_CR, 0);
}


// Deinitialization disables the controller's interrupts and locks the control register with the clock setting that
// Initialization wrote, as Lock() does. The sector lock register is left as it was.
void TestDeinitializationLocksAndStopsInterrupts() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);
	VHAL_CHECK(flash.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(flash.Unlock() == ResultStatus::ok);
	simMtp.MTP_IER = 3;
	simMtp.MTP_ACLR = 0x80;

	VHAL_CHECK(flash.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simMtp.MTP_IER, 0);
	VHAL_CHECK_EQ(simMtp.MTP_CR, 0x03);
	VHAL_CHECK_EQ(simMtp.MTP_ACLR, 0x80);
}


// After Deinitialization every operation that returns a status refuses with noInit and writes no register. A following
// SetParameters works again.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);
	VHAL_CHECK(flash.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(flash.Deinitialization() == ResultStatus::ok);
	simMtp.MTP_KEYR = 0;
	alignas(4) uint8 buffer[8] = {};

	VHAL_CHECK(flash.Unlock() == ResultStatus::noInit);
	VHAL_CHECK(flash.Lock() == ResultStatus::noInit);
	VHAL_CHECK(flash.Read(buffer, std::span<uint8>(buffer, 4)) == ResultStatus::noInit);
	VHAL_CHECK(flash.WriteData(reinterpret_cast<uint32 *>(buffer), buffer, 4) == ResultStatus::noInit);
	VHAL_CHECK(flash.Write(reinterpret_cast<uint16 *>(buffer), 0) == ResultStatus::noInit);
	VHAL_CHECK(flash.PageErase(buffer) == ResultStatus::noInit);
	VHAL_CHECK(flash.SectorErase(0) == ResultStatus::noInit);
	VHAL_CHECK(flash.MassErase() == ResultStatus::noInit);
	VHAL_CHECK(flash.StartSectorErase(0) == ResultStatus::noInit);
	VHAL_CHECK(flash.WaitOperation(1) == ResultStatus::noInit);
	VHAL_CHECK(flash.GetStatus() == ResultStatus::noInit);
	VHAL_CHECK(flash.ClearStatusFlags() == ResultStatus::noInit);
	Result<uint32> optionBytes = flash.ReadOptionBytes();
	VHAL_CHECK(optionBytes.IsErr() && optionBytes.Error() == ResultStatus::noInit);
	VHAL_CHECK(flash.WriteOptionBytes(0) == ResultStatus::noInit);
	VHAL_CHECK(flash.SetReadProtectionLevel(FLASHAdapter001::FlashProtectionLevel::Level0) == ResultStatus::noInit);
	VHAL_CHECK(flash.DisableReadProtection() == ResultStatus::noInit);
	VHAL_CHECK(flash.UnlockOptionBytes() == ResultStatus::noInit);
	VHAL_CHECK(flash.LockOptionBytes() == ResultStatus::noInit);
	VHAL_CHECK_EQ(simMtp.MTP_KEYR, 0);

	VHAL_CHECK(flash.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(flash.Unlock() == ResultStatus::ok);
	VHAL_CHECK_EQ(simMtp.MTP_KEYR, FLASHAdapter001::UnlockKey);
}


// A before-hook that refuses stops Deinitialization with its status and changes nothing: the interrupts stay enabled and the
// controller stays usable.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);
	VHAL_CHECK(flash.SetParameters({}) == ResultStatus::ok);
	simMtp.MTP_IER = 3;
	flash.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	VHAL_CHECK(flash.Deinitialization() == ResultStatus::busy);
	VHAL_CHECK_EQ(simMtp.MTP_IER, 3);
	VHAL_CHECK(flash.Unlock() == ResultStatus::ok);
}


// The hooks run in order: the before-hook, then the port's part (the interrupts are already off when the after-hook runs),
// then the after-hook.
void TestHooksRunInOrder() {
	ResetRegisters();
	FLASHAdapter001 flash(&simMtp, 48000000);
	VHAL_CHECK(flash.SetParameters({}) == ResultStatus::ok);
	simMtp.MTP_IER = 3;
	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		int step = 0;
		int beforeStep = 0;
		int afterStep = 0;
		uint32 interruptsAtAfter = 3;
	};
	HookTrail trail;
	int& beforeStep = trail.beforeStep;
	int& afterStep = trail.afterStep;
	uint32& interruptsAtAfter = trail.interruptsAtAfter;
	flash.beforePeripheryDeinitialization = [&trail]() -> ResultStatus { trail.beforeStep = ++trail.step; return ResultStatus::ok; };
	flash.afterPeripheryDeinitialization = [&trail]() -> ResultStatus {
		trail.afterStep = ++trail.step;
		trail.interruptsAtAfter = simMtp.MTP_IER;
		return ResultStatus::ok;
	};

	VHAL_CHECK(flash.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(beforeStep, 1);
	VHAL_CHECK_EQ(afterStep, 2);
	VHAL_CHECK_EQ(interruptsAtAfter, 0);
}


// An initialized adapter disables its interrupts when it is destroyed.
void TestDestructorTurnsInitializedInterruptsOff() {
	ResetRegisters();
	{
		FLASHAdapter001 flash(&simMtp, 48000000);
		VHAL_CHECK(flash.SetParameters({}) == ResultStatus::ok);
		simMtp.MTP_IER = 3;
	}

	VHAL_CHECK_EQ(simMtp.MTP_IER, 0);
}


// An adapter that was never initialized leaves the interrupt enables as it finds them when it is destroyed.
void TestDestructorLeavesNeverInitializedInterrupts() {
	ResetRegisters();
	{
		FLASHAdapter001 flash(&simMtp, 48000000);
		simMtp.MTP_IER = 3;
	}

	VHAL_CHECK_EQ(simMtp.MTP_IER, 3);
}


}


int main() {
	TestDefaultUnlockIsAccepted();
	TestSecondKeyIsRefused();
	TestDeinitializationLocksAndStopsInterrupts();
	TestDeinitializedRefusesAndRestores();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorTurnsInitializedInterruptsOff();
	TestDestructorLeavesNeverInitializedInterrupts();

	return VhalCheck::Finish("TestFlashAdapter001");
}
