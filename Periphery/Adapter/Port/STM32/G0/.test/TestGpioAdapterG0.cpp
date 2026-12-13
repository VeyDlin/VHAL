#include <VHAL.h>
#include <Stm32G0GpioSim.h>
#include <Adapter/Port/STM32/G0/GpioAdapterG0.h>
#include <cstdio>


// Host tests of the G0 GPIO adapter's Deinitialization(). The register model of GPIOA and GPIOB and of the EXTI lines is in
// shim/Stm32G0GpioSim.h. The checks are: the pin is put back to analog with no pull and push-pull, its neighbours keep their
// configuration, and LL_GPIO_DeInit is not used. The EXTI line is released only when this port owns it. The static
// AlternateInit() and AnalogInit() leave their pins configured after they return, and a local adapter that goes out of scope
// leaves its pin configured, because the adapter has no destructor that deinitializes.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestGpioAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestGpioAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


void ResetCase() {
	simGpioA = GPIO_TypeDef();
	simGpioB = GPIO_TypeDef();
	simExti = SimExti();
}


// The two-bit mode, pull and the output type bit of a pin, read from the registers the adapter writes.
uint32 ModeOf(const GPIO_TypeDef *port, uint32 index) {
	return (port->MODER >> (index * 2U)) & 3U;
}


uint32 PullOf(const GPIO_TypeDef *port, uint32 index) {
	return (port->PUPDR >> (index * 2U)) & 3U;
}


uint32 OutputTypeOf(const GPIO_TypeDef *port, uint32 index) {
	return (port->OTYPER >> index) & 1U;
}


// A probe is not needed for the GPIO adapter: its state is the registers, and the public API reaches them.
GpioAdapterG0::Parameters OutputParameters(GpioAdapterG0::Pull pull, GpioAdapterG0::Mode mode) {
	GpioAdapterG0::Parameters parameters;
	parameters.mode = mode;
	parameters.pull = pull;
	parameters.speed = GpioAdapterG0::Speed::High;
	return parameters;
}


// Deinitialization() puts pin 3 back to analog with no pull and push-pull, and leaves pin 4 of the same port and GPIOB alone.
void TestDeinitializationResetsOnlyItsPin() {
	ResetCase();
	GpioAdapterG0 pinThree(GPIOA, 3);
	GpioAdapterG0 pinFour(GPIOA, 4);
	EXPECT(pinThree.SetParameters(OutputParameters(GpioAdapterG0::Pull::Up, GpioAdapterG0::Mode::Output)) == ResultStatus::ok);
	EXPECT(pinFour.SetParameters(OutputParameters(GpioAdapterG0::Pull::Down, GpioAdapterG0::Mode::OpenDrain)) == ResultStatus::ok);
	simGpioB.MODER = 0x55555555U;
	uint32 portBBefore = simGpioB.MODER;

	EXPECT(pinThree.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(ModeOf(GPIOA, 3), LL_GPIO_MODE_ANALOG);
	EXPECT_EQ(PullOf(GPIOA, 3), LL_GPIO_PULL_NO);
	EXPECT_EQ(OutputTypeOf(GPIOA, 3), LL_GPIO_OUTPUT_PUSHPULL);

	EXPECT_EQ(ModeOf(GPIOA, 4), LL_GPIO_MODE_OUTPUT);
	EXPECT_EQ(PullOf(GPIOA, 4), LL_GPIO_PULL_DOWN);
	EXPECT_EQ(OutputTypeOf(GPIOA, 4), LL_GPIO_OUTPUT_OPENDRAIN);
	EXPECT_EQ(simGpioB.MODER, portBBefore);
}


// Deinitialization() releases the EXTI line of the pin when this port owns it, and leaves the lines of another port alone.
void TestDeinitializationReleasesOnlyAnOwnedExtiLine() {
	ResetCase();
	GpioAdapterG0 pinThree(GPIOA, 3);

	simExti.source[3] = LL_EXTI_CONFIG_PORTA;
	simExti.imr |= (1U << 3);
	simExti.rtsr |= (1U << 3);
	simExti.source[4] = LL_EXTI_CONFIG_PORTB;
	simExti.imr |= (1U << 4);
	simExti.source[5] = LL_EXTI_CONFIG_PORTA;
	simExti.imr |= (1U << 5);

	EXPECT(pinThree.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simExti.imr & (1U << 3), 0);
	EXPECT_EQ(simExti.rtsr & (1U << 3), 0);
	EXPECT_EQ(simExti.imr & (1U << 4), 1U << 4);
	EXPECT_EQ(simExti.imr & (1U << 5), 1U << 5);

	GpioAdapterG0 pinFour(GPIOA, 4);
	EXPECT(pinFour.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simExti.imr & (1U << 4), 1U << 4);
}


// AlternateInit() leaves the pin in alternate mode with its alternate function after it returns: the temporary adapter is gone.
void TestAlternateInitLeavesPinInAlternateMode() {
	ResetCase();
	GpioAdapterG0::AlternateParameters parameters;
	parameters.port = GPIOA;
	parameters.pin = 6;
	parameters.alternate = 1;

	EXPECT(GpioAdapterG0::AlternateInit(parameters) == ResultStatus::ok);
	EXPECT_EQ(ModeOf(GPIOA, 6), LL_GPIO_MODE_ALTERNATE);
	EXPECT_EQ((GPIOA->AFR[0] >> 24) & 0xFU, 1);
}


// AnalogInit() leaves the pin in analog mode after it returns, with the pull it was given.
void TestAnalogInitLeavesPinInAnalogMode() {
	ResetCase();
	GpioAdapterG0::AnalogParameters parameters;
	parameters.port = GPIOA;
	parameters.pin = 7;
	parameters.pull = GpioAdapterG0::Pull::Up;

	EXPECT(GpioAdapterG0::AnalogInit(parameters) == ResultStatus::ok);
	EXPECT_EQ(ModeOf(GPIOA, 7), LL_GPIO_MODE_ANALOG);
	EXPECT_EQ(PullOf(GPIOA, 7), LL_GPIO_PULL_UP);
}


// A local adapter that goes out of scope leaves its pin configured. The adapter has no destructor that deinitializes.
void TestLocalAdapterLeavesPinConfigured() {
	ResetCase();
	{
		GpioAdapterG0 pinTwo(GPIOA, 2);
		EXPECT(pinTwo.SetParameters(OutputParameters(GpioAdapterG0::Pull::Up, GpioAdapterG0::Mode::Output)) == ResultStatus::ok);
	}
	EXPECT_EQ(ModeOf(GPIOA, 2), LL_GPIO_MODE_OUTPUT);
	EXPECT_EQ(PullOf(GPIOA, 2), LL_GPIO_PULL_UP);
}


} // namespace


int main() {
	TestDeinitializationResetsOnlyItsPin();
	TestDeinitializationReleasesOnlyAnOwnedExtiLine();
	TestAlternateInitLeavesPinInAlternateMode();
	TestAnalogInitLeavesPinInAnalogMode();
	TestLocalAdapterLeavesPinConfigured();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 GPIO checks passed\n");
	return 0;
}
