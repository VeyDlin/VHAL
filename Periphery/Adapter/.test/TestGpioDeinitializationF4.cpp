#include <VHAL.h>
#include "GpioExtiSim.h"
#include "GpioExtiShimF4.h"
#include <Adapter/Port/STM32/F4/GPIOAdapterF4.h>
#include <cstdio>


// Host tests of the F4 GPIO Deinitialization(). The pin is returned to analog without LL_GPIO_DeInit, so the port is not reset
// by the call. A temporary adapter built by AlternateInit() keeps its pin: the port has no destructor that undoes it.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestGpioDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


void ResetCase() {
	simExti = SimExti{};
	simLastInit = LL_GPIO_InitTypeDef{};
	simInitCount = 0;
	simLastPinMaskWritten = 0;
	simLastPinModeWritten = 0;
	simLastPinPullWritten = 0;
}


// The pin is the outcome of AlternateInit(): it stays in alternate mode after the temporary adapter is gone.
void TestAlternateInitKeepsPinAlternate() {
	ResetCase();
	GPIOAdapterF4::AlternateParameters alternate;
	alternate.port = GPIOA;
	alternate.pin = 9;
	alternate.alternate = 7;

	EXPECT(GPIOAdapterF4::AlternateInit(alternate) == ResultStatus::ok);
	EXPECT(simLastInit.Mode == LL_GPIO_MODE_ALTERNATE);
	EXPECT(simLastInit.Alternate == 7);
	EXPECT(simLastPinModeWritten != LL_GPIO_MODE_ANALOG);
}


// A local adapter that goes out of scope leaves its pin configured: the last Init written is still the output mode.
void TestLocalAdapterLeavesPinConfigured() {
	ResetCase();
	{
		GPIOAdapterF4 gpio(GPIOA, 9);
		GPIOAdapterF4::Parameters parameters;
		parameters.mode = GPIOAdapterF4::Mode::Output;
		EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	}
	EXPECT(simLastInit.Mode == LL_GPIO_MODE_OUTPUT);
	EXPECT(simInitCount == 1);
	EXPECT(simLastPinModeWritten != LL_GPIO_MODE_ANALOG);
}


// The call writes only this pin (mask 1 << 9) to analog with no pull, and it does not rewrite the port through LL_GPIO_Init.
void TestDeinitializationDoesNotRewritePortInit() {
	ResetCase();
	GPIOAdapterF4 gpio(GPIOA, 9);
	GPIOAdapterF4::Parameters parameters;
	parameters.mode = GPIOAdapterF4::Mode::Output;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	int initsBefore = simInitCount;

	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	EXPECT(simInitCount == initsBefore);
	EXPECT(simLastPinMaskWritten == (1u << 9));
	EXPECT(simLastPinModeWritten == LL_GPIO_MODE_ANALOG);
	EXPECT(simLastPinPullWritten == LL_GPIO_PULL_NO);
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
}


// A pin in an interrupt mode whose EXTI line this port owns has its line switched off by the call.
void TestOwnedExtiLineIsSwitchedOff() {
	ResetCase();
	GPIOAdapterF4 gpio(GPIOA, 9);
	gpio.interruptPeripheryInitialization = []() -> ResultStatus {
		return ResultStatus::ok;
	};
	GPIOAdapterF4::Parameters parameters;
	parameters.mode = GPIOAdapterF4::Mode::InterruptRising;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(1u << 9) == 1);

	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(1u << 9) == 0);
}


// A line that another port selects keeps its interrupt enable: the call does not touch a line that this port does not own.
void TestForeignExtiLineIsKept() {
	ResetCase();
	GPIOAdapterF4 gpio(GPIOA, 9);
	GPIOAdapterF4::Parameters parameters;
	parameters.mode = GPIOAdapterF4::Mode::Output;
	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);

	simExti.source[9] = static_cast<uint32>(GpioExtiVocabulary::Port::B);
	simExti.imr |= 1u << 9;

	EXPECT(gpio.Deinitialization() == ResultStatus::ok);
	EXPECT(LL_EXTI_IsEnabledIT_0_31(1u << 9) == 1);
}


}


int main() {
	TestAlternateInitKeepsPinAlternate();
	TestLocalAdapterLeavesPinConfigured();
	TestDeinitializationDoesNotRewritePortInit();
	TestOwnedExtiLineIsSwitchedOff();
	TestForeignExtiLineIsKept();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestGpioDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestGpioDeinitializationF4: all checks passed\n");
	return 0;
}
