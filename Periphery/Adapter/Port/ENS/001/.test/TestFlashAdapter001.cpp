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


}


int main() {
	TestDefaultUnlockIsAccepted();
	TestSecondKeyIsRefused();

	return VhalCheck::Finish("TestFlashAdapter001");
}
