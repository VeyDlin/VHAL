#include <VHAL.h>
#include <Ens001Sim.h>
#include <VhalCheck.h>
#include <Adapter/Port/ENS/001/GPIOAdapter001.h>


namespace {


// The pin under test is pin 3, which has its ALTF field in ALTFL at bits 6 and 7, and its enables at bit 3 of each register.
constexpr uint32 testedPin = 1u << 3;
constexpr uint32 testedPinAltfl = 3u << 6;
// A second pin of the same port, on the same register, with an interrupt line of its own.
constexpr uint32 otherPin = 1u << 5;


void ResetRegisters() {
	simGpio = {};
	simExti = {};
}


// Returns true when the two values agree on every bit outside the given mask.
bool SameOutside(uint32 before, uint32 after, uint32 mask) {
	return (before & ~mask) == (after & ~mask);
}


// The pin becomes an input with no pull: the output enable and the pulls and open-drain bit are cleared, and the input enable
// is set. ALTF and ANAEN are not changed, because the ENS sources do not document the GPIO value of ALTF.
void TestDeinitializationMakesPinInputWithoutPull() {
	ResetRegisters();
	GPIOAdapter001 gpio(CMSDK_GPIO, 3);
	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::Output, GPIOAdapter001::Pull::Up }) == ResultStatus::ok);
	VHAL_CHECK(simGpio.OE & testedPin);
	VHAL_CHECK(simGpio.PU & testedPin);
	CMSDK_GPIO_TypeDef before = simGpio;

	VHAL_CHECK(gpio.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simGpio.ALTFL, before.ALTFL);
	VHAL_CHECK_EQ(simGpio.ALTFH, before.ALTFH);
	VHAL_CHECK_EQ(simGpio.ANAEN, before.ANAEN);
	VHAL_CHECK_EQ(simGpio.OE & testedPin, 0);
	VHAL_CHECK_EQ(simGpio.IE & testedPin, testedPin);
	VHAL_CHECK_EQ(simGpio.PU & testedPin, 0);
	VHAL_CHECK_EQ(simGpio.PD & testedPin, 0);
	VHAL_CHECK_EQ(simGpio.ODEN & testedPin, 0);
}


// Deinitialization changes only the bits of its own pin. Every other pin keeps its bits in each register of the port, whatever
// they were before the call.
void TestOtherPinsOfPortAreUntouched() {
	ResetRegisters();
	GPIOAdapter001 gpio(CMSDK_GPIO, 3);
	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::OpenDrain, GPIOAdapter001::Pull::Down }) == ResultStatus::ok);
	simGpio.DATAOUT = 0x00A5A5A5;
	simGpio.PU = 0x00F0F0F0;
	simGpio.PD = 0x000F0F0F;
	simGpio.CS = 0x00123456;
	simGpio.ALTFL = 0x0F0F0F0F;
	simGpio.ALTFH = 0x00ABCDEF;
	simGpio.ODEN |= 0x00F0F0F0;
	simGpio.OE |= 0x00F0F0F0;
	simGpio.IE = 0x00FFFF00;
	simGpio.ANAEN = 0x00555555;
	CMSDK_GPIO_TypeDef before = simGpio;

	VHAL_CHECK(gpio.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK(SameOutside(before.DATAOUT, simGpio.DATAOUT, testedPin));
	VHAL_CHECK(SameOutside(before.PU, simGpio.PU, testedPin));
	VHAL_CHECK(SameOutside(before.PD, simGpio.PD, testedPin));
	VHAL_CHECK(SameOutside(before.CS, simGpio.CS, testedPin));
	VHAL_CHECK(SameOutside(before.ALTFL, simGpio.ALTFL, 0));
	VHAL_CHECK(SameOutside(before.ALTFH, simGpio.ALTFH, 0));
	VHAL_CHECK(SameOutside(before.ODEN, simGpio.ODEN, testedPin));
	VHAL_CHECK(SameOutside(before.OE, simGpio.OE, testedPin));
	VHAL_CHECK(SameOutside(before.IE, simGpio.IE, testedPin));
	VHAL_CHECK(SameOutside(before.ANAEN, simGpio.ANAEN, 0));
}


// An interrupt pin releases its own EXTI line: its mask and edge selections are cleared and its pending flag is cleared. The
// interrupt mask and the edges of another pin's line stay.
void TestDeinitializationReleasesOwnInterruptLine() {
	ResetRegisters();
	GPIOAdapter001 gpio(CMSDK_GPIO, 3);
	gpio.interruptPeripheryInitialization = []() -> ResultStatus { return ResultStatus::ok; };
	simExti.IMR = otherPin;
	simExti.RTSR = otherPin;
	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::InterruptRisingFalling }) == ResultStatus::ok);
	VHAL_CHECK(simExti.IMR & testedPin);
	VHAL_CHECK(simExti.FTSR & testedPin);

	VHAL_CHECK(gpio.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simExti.IMR & testedPin, 0);
	VHAL_CHECK_EQ(simExti.RTSR & testedPin, 0);
	VHAL_CHECK_EQ(simExti.FTSR & testedPin, 0);
	VHAL_CHECK_EQ(simExti.RISE_PEND_CLR, testedPin);
	VHAL_CHECK_EQ(simExti.FALL_PEND_CLR, testedPin);
	VHAL_CHECK_EQ(simExti.IMR & otherPin, otherPin);
	VHAL_CHECK_EQ(simExti.RTSR & otherPin, otherPin);
}


// An event pin releases its own event mask and its rising edge.
void TestDeinitializationReleasesOwnEventLine() {
	ResetRegisters();
	GPIOAdapter001 gpio(CMSDK_GPIO, 3);
	gpio.eventPeripheryInitialization = []() -> ResultStatus { return ResultStatus::ok; };
	simExti.EMR = otherPin;
	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::EventRising }) == ResultStatus::ok);
	VHAL_CHECK(simExti.EMR & testedPin);

	VHAL_CHECK(gpio.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(simExti.EMR & testedPin, 0);
	VHAL_CHECK_EQ(simExti.RTSR & testedPin, 0);
	VHAL_CHECK_EQ(simExti.EMR & otherPin, otherPin);
}


// The hooks run in order: the before-hook, then the port's part (the pin is already analog when the after-hook runs), then the
// after-hook.
void TestHooksRunInOrder() {
	ResetRegisters();
	GPIOAdapter001 gpio(CMSDK_GPIO, 3);
	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::Output }) == ResultStatus::ok);
	// The hooks write into one trail, which the lambdas capture by reference: a Callback::Function holds two pointers' worth of state.
	struct HookTrail {
		int step = 0;
		int beforeStep = 0;
		int afterStep = 0;
		uint32 outputAtAfter = testedPin;
	};
	HookTrail trail;
	int& beforeStep = trail.beforeStep;
	int& afterStep = trail.afterStep;
	uint32& outputAtAfter = trail.outputAtAfter;
	gpio.beforePeripheryDeinitialization = [&trail]() -> ResultStatus { trail.beforeStep = ++trail.step; return ResultStatus::ok; };
	gpio.afterPeripheryDeinitialization = [&trail]() -> ResultStatus {
		trail.afterStep = ++trail.step;
		trail.outputAtAfter = simGpio.OE & testedPin;
		return ResultStatus::ok;
	};

	VHAL_CHECK(gpio.Deinitialization() == ResultStatus::ok);
	VHAL_CHECK_EQ(beforeStep, 1);
	VHAL_CHECK_EQ(afterStep, 2);
	VHAL_CHECK_EQ(outputAtAfter, 0);
}


// A before-hook that refuses stops Deinitialization with its status and changes nothing: the pin keeps its output enable.
void TestFailingBeforeHookChangesNothing() {
	ResetRegisters();
	GPIOAdapter001 gpio(CMSDK_GPIO, 3);
	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::Output }) == ResultStatus::ok);
	gpio.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	VHAL_CHECK(gpio.Deinitialization() == ResultStatus::busy);
	VHAL_CHECK_EQ(simGpio.OE & testedPin, testedPin);
	VHAL_CHECK_EQ(simGpio.ANAEN & testedPin, 0);
}


// SetParameters configures the pin again after Deinitialization.
void TestSetParametersWorksAfterDeinitialization() {
	ResetRegisters();
	GPIOAdapter001 gpio(CMSDK_GPIO, 3);
	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::Output }) == ResultStatus::ok);
	VHAL_CHECK(gpio.Deinitialization() == ResultStatus::ok);

	VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::Output }) == ResultStatus::ok);
	VHAL_CHECK_EQ(simGpio.OE & testedPin, testedPin);
}


// AlternateInit leaves its pin in the alternate function after it returns: the temporary adapter has no destructor that
// resets the pin.
void TestAlternateInitLeavesPinAlternate() {
	ResetRegisters();
	VHAL_CHECK(GPIOAdapter001::AlternateInit({ CMSDK_GPIO, 3, 2, GPIOAdapter001::Pull::None, GPIOAdapter001::Speed::Low }) == ResultStatus::ok);
	VHAL_CHECK_EQ((simGpio.ALTFL & testedPinAltfl) >> 6, 2);
	VHAL_CHECK_EQ(simGpio.ANAEN & testedPin, 0);
}


// A local adapter that goes out of scope leaves its pin configured: the destructor does not call Deinitialization.
void TestLocalAdapterLeavesPinConfigured() {
	ResetRegisters();
	{
		GPIOAdapter001 gpio(CMSDK_GPIO, 3);
		VHAL_CHECK(gpio.SetParameters({ GPIOAdapter001::Mode::Output }) == ResultStatus::ok);
	}

	VHAL_CHECK_EQ(simGpio.OE & testedPin, testedPin);
	VHAL_CHECK_EQ(simGpio.ANAEN & testedPin, 0);
}


}


int main() {
	TestDeinitializationMakesPinInputWithoutPull();
	TestOtherPinsOfPortAreUntouched();
	TestDeinitializationReleasesOwnInterruptLine();
	TestDeinitializationReleasesOwnEventLine();
	TestHooksRunInOrder();
	TestFailingBeforeHookChangesNothing();
	TestSetParametersWorksAfterDeinitialization();
	TestAlternateInitLeavesPinAlternate();
	TestLocalAdapterLeavesPinConfigured();

	return VhalCheck::Finish("TestGpioAdapter001");
}
