#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/TIMAdapter001.h>


namespace {


void ResetRegisters() {
	simTimer0 = {};
	simTimer1 = {};
	simSyscon = {};
}


// Exposes the prescaler the adapter has stored.
class TIMProbe : public TIMAdapter001 {
public:
	using TIMAdapter001::TIMAdapter001;

	uint32 StoredPrescaler() const {
		return parameters.prescaler;
	}
};


// The timer has no prescaler register: a zero prescaler is the only value it runs at, so zero is accepted.
void TestZeroPrescalerIsAccepted() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);

	VHAL_CHECK(timer.SetPrescaler(0) == ResultStatus::ok);
	VHAL_CHECK_EQ(timer.StoredPrescaler(), 0);
}


// A non-zero prescaler cannot be applied, so it is refused with a status and the stored prescaler stays zero.
void TestNonZeroPrescalerIsRefused() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);

	VHAL_CHECK(timer.SetPrescaler(1) == ResultStatus::notSupported);
	VHAL_CHECK_EQ(timer.StoredPrescaler(), 0);
}


// Deinitialization stops the counter and disables the update interrupt. The clock gate stays on, because the BSP owns the clock.
// The external-clock bits of CTRL are not the adapter's, so they keep their values, and the other timer is left as it was.
void TestDeinitializationStopsCounter() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);
	VHAL_CHECK(timer.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(timer.EnableInterrupt({ TIMAdapter001::Interrupt::Update }) == ResultStatus::ok);
	timer.EnableCounter(true);
	simTimer0.CTRL |= (1 << 1);
	simTimer1.CTRL = (1 << 0) | (1 << 3);

	VHAL_CHECK(timer.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simTimer0.CTRL & (1 << 0), 0);
	VHAL_CHECK_EQ(simTimer0.CTRL & (1 << 3), 0);
	VHAL_CHECK_EQ(simTimer0.CTRL & (1 << 1), 1 << 1);
	VHAL_CHECK_EQ(simSyscon.APB_CLKEN & (1 << 8), 1 << 8);
	VHAL_CHECK_EQ(simTimer1.CTRL, (1 << 0) | (1 << 3));
}


// After Deinitialization the operations that return a status refuse with noInit and write no register. A following SetParameters
// works again.
void TestDeinitializedRefusesAndRestores() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);
	VHAL_CHECK(timer.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(timer.Deinitialization() == ResultStatus::ok);
	uint32 control = simTimer0.CTRL;

	VHAL_CHECK(timer.SetPrescaler(0) == ResultStatus::noInit);
	VHAL_CHECK(timer.SetPrescaler(1) == ResultStatus::noInit);
	VHAL_CHECK(timer.EnableInterrupt({ TIMAdapter001::Interrupt::Update }) == ResultStatus::noInit);
	VHAL_CHECK(timer.DisableInterrupt({ TIMAdapter001::Interrupt::Update }) == ResultStatus::noInit);
	VHAL_CHECK(timer.EnableDMARequest({}) == ResultStatus::noInit);
	VHAL_CHECK(timer.DisableDMARequest({}) == ResultStatus::noInit);
	VHAL_CHECK_EQ(simTimer0.CTRL, control);
	VHAL_CHECK_EQ(timer.StoredPrescaler(), 0);

	VHAL_CHECK(timer.SetParameters({}) == ResultStatus::ok);
	VHAL_CHECK(timer.SetPrescaler(0) == ResultStatus::ok);
	VHAL_CHECK(timer.EnableInterrupt({ TIMAdapter001::Interrupt::Update }) == ResultStatus::ok);
	VHAL_CHECK_EQ(simTimer0.CTRL & (1 << 3), 1 << 3);
}


// A before-hook that refuses stops Deinitialization with its status and changes nothing: the counter stays on and the state stays
// initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);
	VHAL_CHECK(timer.SetParameters({}) == ResultStatus::ok);
	timer.EnableCounter(true);
	timer.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	VHAL_CHECK(timer.Deinitialization() == ResultStatus::busy);
	VHAL_CHECK_EQ(simTimer0.CTRL & (1 << 0), 1 << 0);
	VHAL_CHECK(timer.SetPrescaler(0) == ResultStatus::ok);
}


// The hooks run in order: the before-hook, then the port's part (the counter is already stopped when the after-hook runs), then
// the after-hook.
void TestHooksRunInOrder() {
	ResetRegisters();
	TIMProbe timer(CMSDK_TIMER0, 32000000);
	VHAL_CHECK(timer.SetParameters({}) == ResultStatus::ok);
	timer.EnableCounter(true);
	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		int step = 0;
		int beforeStep = 0;
		int afterStep = 0;
		uint32 counterAtAfter = 1;
	};
	HookTrail trail;
	int& beforeStep = trail.beforeStep;
	int& afterStep = trail.afterStep;
	uint32& counterAtAfter = trail.counterAtAfter;
	timer.beforePeripheryDeinitialization = [&trail]() -> ResultStatus { trail.beforeStep = ++trail.step; return ResultStatus::ok; };
	timer.afterPeripheryDeinitialization = [&trail]() -> ResultStatus {
		trail.afterStep = ++trail.step;
		trail.counterAtAfter = simTimer0.CTRL & (1 << 0);
		return ResultStatus::ok;
	};

	VHAL_CHECK(timer.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(beforeStep, 1);
	VHAL_CHECK_EQ(afterStep, 2);
	VHAL_CHECK_EQ(counterAtAfter, 0);
}


// An initialized adapter stops the counter when it is destroyed.
void TestDestructorStopsInitializedCounter() {
	ResetRegisters();
	{
		TIMAdapter001 timer(CMSDK_TIMER0, 32000000);
		VHAL_CHECK(timer.SetParameters({}) == ResultStatus::ok);
		simTimer0.CTRL = (1 << 0);
	}

	VHAL_CHECK_EQ(simTimer0.CTRL & (1 << 0), 0);
}


// An adapter that was never initialized leaves the counter as it finds it when it is destroyed.
void TestDestructorLeavesNeverInitializedCounter() {
	ResetRegisters();
	{
		TIMAdapter001 timer(CMSDK_TIMER0, 32000000);
		simTimer0.CTRL = (1 << 0);
	}

	VHAL_CHECK_EQ(simTimer0.CTRL & (1 << 0), 1 << 0);
}


}


int main() {
	TestZeroPrescalerIsAccepted();
	TestNonZeroPrescalerIsRefused();
	TestDeinitializationStopsCounter();
	TestDeinitializedRefusesAndRestores();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunInOrder();
	TestDestructorStopsInitializedCounter();
	TestDestructorLeavesNeverInitializedCounter();

	return VhalCheck::Finish("TestTimAdapter001");
}
