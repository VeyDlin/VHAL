#include <VHAL.h>
#include "GpioExtiSim.h"
#include "GpioExtiShimF4.h"
#include <Adapter/Port/STM32/F4/GPIOAdapterF4.h>
#include <cstdio>


// Host tests of the F4 GPIO mode mapping for the modes that GpioExtiScenarios does not cover. The open-drain alternate function
// must reach the pin as alternate mode with the open-drain output type, as on the F1 port.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestGpioModeF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


void TestAlternateOpenDrainIsAlternateWithOpenDrainOutput() {
	GPIOAdapterF4 gpio(GPIOA, 9);
	GPIOAdapterF4::Parameters parameters;
	parameters.mode = GPIOAdapterF4::Mode::AlternateOpenDrain;
	parameters.pull = GPIOAdapterF4::Pull::None;
	parameters.speed = GPIOAdapterF4::Speed::Medium;

	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simLastInit.Mode == LL_GPIO_MODE_ALTERNATE);
	EXPECT(simLastInit.OutputType == LL_GPIO_OUTPUT_OPENDRAIN);
}


void TestAlternatePushPullIsAlternateWithPushPullOutput() {
	GPIOAdapterF4 gpio(GPIOA, 9);
	GPIOAdapterF4::Parameters parameters;
	parameters.mode = GPIOAdapterF4::Mode::Alternate;
	parameters.pull = GPIOAdapterF4::Pull::None;
	parameters.speed = GPIOAdapterF4::Speed::Medium;

	EXPECT(gpio.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simLastInit.Mode == LL_GPIO_MODE_ALTERNATE);
	EXPECT(simLastInit.OutputType == LL_GPIO_OUTPUT_PUSHPULL);
}


}


int main() {
	TestAlternateOpenDrainIsAlternateWithOpenDrainOutput();
	TestAlternatePushPullIsAlternateWithPushPullOutput();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestGpioModeF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestGpioModeF4: all checks passed\n");
	return 0;
}
