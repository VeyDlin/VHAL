#include <VHAL.h>
#include <Stm32F1GpioSim.h>
#include <Adapter/Port/STM32/F1/GPIOAdapterF1.h>
#include <cstdio>


// Host tests of the F1 GPIO Deinitialization(). The pin goes back to analog mode through its own CRL or CRH field. LL_GPIO_DeInit
// is not called, because it resets the whole port. A temporary adapter built by AlternateInit() keeps its pin, because the port
// has no destructor that undoes it.


namespace {


int failureCount = 0;


void Expect(bool condition, const char *expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestGpioDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


void ResetCase() {
	simExti = SimExti();
	simApb2Clocks = 0;
	simApb2ClockWrites = 0;
	simInitCalls = 0;
	simLastInit = LL_GPIO_InitTypeDef();
	simLastInitPort = nullptr;
	simLastPinMode = 0;
	simLastPinPull = 0;
	simPullWrites = 0;
	simModeWrites = 0;
	simLastModePinMask = 0;
	simLastModePort = nullptr;
	simLastPullPinMask = 0;
}


// The pin is the outcome of AlternateInit(): it stays in alternate mode after the temporary adapter is gone.
void TestAlternateInitKeepsPinAlternate() {
	ResetCase();
	GPIOAdapterF1::AlternateParameters alternate;
	alternate.port = GPIOA;
	alternate.pin = 9;
	alternate.alternate = 0;

	EXPECT(GPIOAdapterF1::AlternateInit(alternate) == ResultStatus::ok);
	EXPECT(simLastInit.Mode == LL_GPIO_MODE_ALTERNATE);
	EXPECT(simModeWrites == 0);
}


// A local adapter that goes out of scope leaves its pin configured: the last Init written is still the output mode.
void TestLocalAdapterLeavesPinConfigured() {
	ResetCase();
	{
		GPIOAdapterF1 gpio(GPIOA, 9);
		GPIOAdapterF1::Parameters parameters;
		parameters.mode = GPIOAdapterF1::Mode::Output;
		EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	}
	EXPECT(simLastInit.Mode == LL_GPIO_MODE_OUTPUT);
	EXPECT(simInitCalls == 1);
	EXPECT(simLastInitPort == GPIOA);
}


// The call moves only this pin, on this port, to analog mode. It does not rewrite the port through LL_GPIO_Init, and it does
// not write the pull: an analog pin has no pull, and the ODR bit of the pin keeps its value.
void TestDeinitializationReturnsOnlyThisPinToAnalog() {
	ResetCase();
	GPIOAdapterF1 gpio(GPIOB, 3);
	GPIOAdapterF1::Parameters parameters;
	parameters.mode = GPIOAdapterF1::Mode::Input;
	parameters.pull = GPIOAdapterF1::Pull::Up;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	uint32 initCallsBefore = simInitCalls;
	uint32 pullWritesBefore = simPullWrites;

	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	EXPECT(simInitCalls == initCallsBefore);
	EXPECT(simModeWrites == 1);
	EXPECT(simLastModePort == GPIOB);
	EXPECT(simLastModePinMask == (1u << 3));
	EXPECT(simLastPinMode == LL_GPIO_MODE_ANALOG);
	EXPECT(simPullWrites == pullWritesBefore);
}


// A pin in an interrupt mode whose EXTI line this port owns has its line switched off by the call.
void TestOwnedExtiLineIsSwitchedOff() {
	ResetCase();
	GPIOAdapterF1 gpio(GPIOA, 9);
	gpio.interruptPeripheryInitialization = []() -> ResultStatus {
		return ResultStatus::ok;
	};
	GPIOAdapterF1::Parameters parameters;
	parameters.mode = GPIOAdapterF1::Mode::InterruptRising;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(1u << 9) == 1);
	EXPECT(LL_EXTI_IsEnabledRisingTrig_0_31(1u << 9) == 1);

	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(1u << 9) == 0);
	EXPECT(LL_EXTI_IsEnabledRisingTrig_0_31(1u << 9) == 0);
}


// A line that another port selects keeps its interrupt enable: the call does not touch a line that this port does not own.
void TestForeignExtiLineIsKept() {
	ResetCase();
	GPIOAdapterF1 gpio(GPIOA, 9);
	GPIOAdapterF1::Parameters parameters;
	parameters.mode = GPIOAdapterF1::Mode::Output;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);

	simExti.source[9] = static_cast<uint32>(GpioExtiVocabulary::Port::B);
	simExti.imr |= 1u << 9;

	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(1u << 9) == 1);
	EXPECT(simModeWrites == 1);
}


// A failing before-hook changes nothing: the status is returned, the pin is not written, and the after-hook does not run.
void TestBeforeHookFailureChangesNothing() {
	ResetCase();
	GPIOAdapterF1 gpio(GPIOA, 9);
	GPIOAdapterF1::Parameters parameters;
	parameters.mode = GPIOAdapterF1::Mode::Output;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	int afterCalls = 0;
	gpio.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::error;
	};
	gpio.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(gpio.Deinitialization() == ResultStatus::error);
	EXPECT(simModeWrites == 0);
	EXPECT(afterCalls == 0);
}


// The hooks run in order: before, then the pin write, then after.
void TestHooksRunInOrder() {
	ResetCase();
	GPIOAdapterF1 gpio(GPIOA, 9);
	GPIOAdapterF1::Parameters parameters;
	parameters.mode = GPIOAdapterF1::Mode::Output;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	uint32 writesSeenByBefore = 99;
	uint32 writesSeenByAfter = 99;
	gpio.beforePeripheryDeinitialization = [&writesSeenByBefore]() -> ResultStatus {
		writesSeenByBefore = simModeWrites;
		return ResultStatus::ok;
	};
	gpio.afterPeripheryDeinitialization = [&writesSeenByAfter]() -> ResultStatus {
		writesSeenByAfter = simModeWrites;
		return ResultStatus::ok;
	};

	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	EXPECT(writesSeenByBefore == 0);
	EXPECT(writesSeenByAfter == 1);
}


// After a deinitialization the adapter can be configured again, and the next configuration writes the port through LL_GPIO_Init.
void TestSetParametersAfterDeinitializationWorks() {
	ResetCase();
	GPIOAdapterF1 gpio(GPIOA, 9);
	GPIOAdapterF1::Parameters parameters;
	parameters.mode = GPIOAdapterF1::Mode::Output;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	uint32 initCallsBefore = simInitCalls;

	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simInitCalls == initCallsBefore + 1);
	EXPECT(simLastInit.Mode == LL_GPIO_MODE_OUTPUT);
}


}


int main() {
	TestAlternateInitKeepsPinAlternate();
	TestLocalAdapterLeavesPinConfigured();
	TestDeinitializationReturnsOnlyThisPinToAnalog();
	TestOwnedExtiLineIsSwitchedOff();
	TestForeignExtiLineIsKept();
	TestBeforeHookFailureChangesNothing();
	TestHooksRunInOrder();
	TestSetParametersAfterDeinitializationWorks();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestGpioDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestGpioDeinitializationF1: all checks passed\n");
	return 0;
}
