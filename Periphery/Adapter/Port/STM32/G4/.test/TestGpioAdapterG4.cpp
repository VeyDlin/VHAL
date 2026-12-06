#include <VHAL.h>
#include <Stm32G4GpioSim.h>
#include <Adapter/Port/STM32/G4/GPIOAdapterG4.h>
#include <cstdio>


// Host tests of the G4 GPIO adapter's Deinitialization(): the pin goes back to analog with no pull, and no other pin of its port is
// written. The EXTI line is released only when this pin owns it, and the hooks run in order. The destructor turns off an
// initialized pin only.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestGpioAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestGpioAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The state is readable by a derived class only: the tests read it through this probe.
class GpioStateProbe: public GPIOAdapterG4 {
public:
	GpioStateProbe(GPIO_TypeDef *gpioPort, uint8 gpioPin): GPIOAdapterG4(gpioPort, gpioPin) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


void ResetSimulation() {
	simExti = SimExti{};
	simPinCalls.clear();
	simInitCount = 0;
}


GPIOAdapterG4::Parameters OutputWithPullUp() {
	GPIOAdapterG4::Parameters parameters;
	parameters.mode = GPIOAdapterG4::Mode::Output;
	parameters.pull = GPIOAdapterG4::Pull::Up;
	parameters.speed = GPIOAdapterG4::Speed::High;
	return parameters;
}


// Deinitialization() sets the pin to analog with no pull, as the reset state of its MODER and PUPDR fields. It writes that pin only.
void TestDeinitializationReturnsOwnPinToAnalogWithoutPull() {
	ResetSimulation();
	GpioStateProbe pin(GPIOA, 5);
	EXPECT(pin.SetParameters(OutputWithPullUp()) == ResultStatus::ok);
	simPinCalls.clear();

	EXPECT(pin.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simPinCalls.size(), 2);
	EXPECT(simPinCalls.size() == 2 && simPinCalls[0].isPull && simPinCalls[0].value == LL_GPIO_PULL_NO);
	EXPECT(simPinCalls.size() == 2 && !simPinCalls[1].isPull && simPinCalls[1].value == LL_GPIO_MODE_ANALOG);
	EXPECT(simPinCalls.size() == 2 && simPinCalls[0].pin == (1U << 5) && simPinCalls[1].pin == (1U << 5));
	EXPECT(simPinCalls.size() == 2 && simPinCalls[0].port == GPIOA && simPinCalls[1].port == GPIOA);
	EXPECT(pin.State() == IAdapter::PeripheryState::deinitialized);
}


// An interrupt pin that owns its EXTI line masks the line. The port selection of the line stays on this pin's port.
void TestInterruptLineMaskedWhenOwned() {
	ResetSimulation();
	GpioStateProbe pin(GPIOA, 3);
	pin.interruptPeripheryInitialization = [] () -> ResultStatus { return ResultStatus::ok; };
	GPIOAdapterG4::Parameters parameters;
	parameters.mode = GPIOAdapterG4::Mode::InterruptRising;
	EXPECT(pin.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simExti.imr & (1U << 3));
	EXPECT_EQ(simExti.source[3], LL_SYSCFG_EXTI_PORTA);

	EXPECT(pin.Deinitialization() == ResultStatus::ok);
	EXPECT(!(simExti.imr & (1U << 3)));
	EXPECT(!(simExti.rtsr & (1U << 3)));
	EXPECT_EQ(simExti.source[3], LL_SYSCFG_EXTI_PORTA);
}


// A pin that does not own a line in use leaves that line as it is: another port's interrupt keeps its mask and its selection.
void TestInterruptLineOfAnotherPortIsLeftAlone() {
	ResetSimulation();
	simExti.imr |= 1U << 3;
	simExti.rtsr |= 1U << 3;
	simExti.source[3] = LL_SYSCFG_EXTI_PORTB;

	GpioStateProbe pin(GPIOA, 3);
	EXPECT(pin.Deinitialization() == ResultStatus::ok);
	EXPECT(simExti.imr & (1U << 3));
	EXPECT(simExti.rtsr & (1U << 3));
	EXPECT_EQ(simExti.source[3], LL_SYSCFG_EXTI_PORTB);
}


// A refused pin's SetParameters() brings it back: the configuration is written again and the state is initialized.
void TestSetParametersWorksAgainAfterDeinitialization() {
	ResetSimulation();
	GpioStateProbe pin(GPIOA, 5);
	EXPECT(pin.SetParameters(OutputWithPullUp()) == ResultStatus::ok);
	EXPECT(pin.Deinitialization() == ResultStatus::ok);
	simPinCalls.clear();

	EXPECT(pin.SetParameters(OutputWithPullUp()) == ResultStatus::ok);
	EXPECT(pin.State() == IAdapter::PeripheryState::initialized);
	EXPECT_EQ(simInitCount, 2);
}


// A failing before-hook stops the call with its status, and the pin is untouched. The after-hook runs last with the state already
// deinitialized, and its failing status is returned without undoing the deinitialization.
void TestHookOrderAndFailingHooks() {
	ResetSimulation();
	GpioStateProbe pin(GPIOA, 5);
	EXPECT(pin.SetParameters(OutputWithPullUp()) == ResultStatus::ok);
	simPinCalls.clear();
	int afterCount = 0;
	pin.beforePeripheryDeinitialization = [] () -> ResultStatus { return ResultStatus::busy; };
	pin.afterPeripheryDeinitialization = [&afterCount] () -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(pin.Deinitialization() == ResultStatus::busy);
	EXPECT(simPinCalls.empty());
	EXPECT_EQ(afterCount, 0);
	EXPECT(pin.State() == IAdapter::PeripheryState::initialized);

	pin.beforePeripheryDeinitialization = nullptr;
	IAdapter::PeripheryState stateInAfterHook = IAdapter::PeripheryState::notInitialized;
	pin.afterPeripheryDeinitialization = [&pin, &stateInAfterHook] () -> ResultStatus {
		stateInAfterHook = pin.State();
		return ResultStatus::error;
	};
	EXPECT(pin.Deinitialization() == ResultStatus::error);
	EXPECT(stateInAfterHook == IAdapter::PeripheryState::deinitialized);
	EXPECT(pin.State() == IAdapter::PeripheryState::deinitialized);
}


// The static helpers build a temporary adapter that goes out of scope at once. Its destructor must not reset the pin, so the pin
// keeps the mode the helper gave it.
void TestAlternateInitLeavesPinInAlternateMode() {
	ResetSimulation();
	EXPECT(GPIOAdapterG4::AlternateInit({ GPIOA, 5, 7, GPIOAdapterG4::Pull::None, GPIOAdapterG4::Speed::Low }) == ResultStatus::ok);
	EXPECT_EQ(simInitMode, LL_GPIO_MODE_ALTERNATE);
	EXPECT(simPinCalls.empty());
}


void TestAnalogInitLeavesPinAsConfigured() {
	ResetSimulation();
	EXPECT(GPIOAdapterG4::AnalogInit({ GPIOA, 5, GPIOAdapterG4::Pull::None }) == ResultStatus::ok);
	EXPECT_EQ(simInitMode, LL_GPIO_MODE_ANALOG);
	EXPECT(simPinCalls.empty());
}


// A local adapter that goes out of scope leaves its pin as it was configured: no reset is written.
void TestLocalAdapterLeavesPinConfigured() {
	ResetSimulation();
	{
		GPIOAdapterG4 pin(GPIOA, 5);
		EXPECT(pin.SetParameters(OutputWithPullUp()) == ResultStatus::ok);
		simPinCalls.clear();
	}
	EXPECT(simPinCalls.empty());
}


}


int main() {
	TestDeinitializationReturnsOwnPinToAnalogWithoutPull();
	TestInterruptLineMaskedWhenOwned();
	TestInterruptLineOfAnotherPortIsLeftAlone();
	TestSetParametersWorksAgainAfterDeinitialization();
	TestHookOrderAndFailingHooks();
	TestAlternateInitLeavesPinInAlternateMode();
	TestAnalogInitLeavesPinAsConfigured();
	TestLocalAdapterLeavesPinConfigured();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestGpioAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestGpioAdapterG4: all checks passed\n");
	return 0;
}
