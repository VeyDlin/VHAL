#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/IWDGAdapter001.h>


namespace {


// INTEN and RESEN, the control value that Initialization writes and that keeps the watchdog armed.
constexpr uint32 armedControl = (1 << 0) | (1 << 1);
// A bus clock of 1 kHz makes the load value equal to the deadline in milliseconds.
constexpr uint32 busClockHz = 1000;


void ResetRegisters() {
	simWdt = {};
	simSyscon = {};
}


// Deinitialization of the watchdog is not supported: the watchdog stays armed, calls no hook and keeps its state, so the
// deadline it was started with is still in force.
void TestDeinitializationIsNotSupported() {
	ResetRegisters();
	IWDGAdapter001 wdg(CMSDK_WATCHDOG, busClockHz);
	VHAL_CHECK(wdg.SetParameters({ 1000 }) == ResultStatus::ok);
	int hookCalls = 0;
	wdg.beforePeripheryDeinitialization = [&]() -> ResultStatus { hookCalls++; return ResultStatus::ok; };
	wdg.afterPeripheryDeinitialization = [&]() -> ResultStatus { hookCalls++; return ResultStatus::ok; };

	VHAL_CHECK(wdg.Deinitialization() == ResultStatus::notSupported);
	VHAL_CHECK_EQ(hookCalls, 0);
	VHAL_CHECK_EQ(simWdt.CTRL, armedControl);
	VHAL_CHECK_EQ(simWdt.LOAD, busClockHz);
	VHAL_CHECK_EQ(wdg.GetDeadlineMs(), 1000);
}


// After the refused Deinitialization, Reset still reloads the counter and SetParameters still works.
void TestResetStillWorksAfterRefusal() {
	ResetRegisters();
	IWDGAdapter001 wdg(CMSDK_WATCHDOG, busClockHz);
	VHAL_CHECK(wdg.SetParameters({ 1000 }) == ResultStatus::ok);
	VHAL_CHECK(wdg.Deinitialization() == ResultStatus::notSupported);

	simWdt.INTCLR = 0;
	wdg.Reset();
	VHAL_CHECK_EQ(simWdt.INTCLR, 1);
	VHAL_CHECK_EQ(simWdt.LOCK, 0);
	VHAL_CHECK(wdg.SetParameters({ 1000 }) == ResultStatus::ok);
}


// Destroying an initialized adapter leaves the watchdog armed: the destructor does not stop it, because the hardware cannot be stopped.
void TestDestructorLeavesWatchdogArmed() {
	ResetRegisters();
	{
		IWDGAdapter001 wdg(CMSDK_WATCHDOG, busClockHz);
		VHAL_CHECK(wdg.SetParameters({ 1000 }) == ResultStatus::ok);
	}

	VHAL_CHECK_EQ(simWdt.CTRL, armedControl);
}


}


int main() {
	TestDeinitializationIsNotSupported();
	TestResetStillWorksAfterRefusal();
	TestDestructorLeavesWatchdogArmed();

	return VhalCheck::Finish("TestIwdgAdapter001");
}
