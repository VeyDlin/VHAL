#include <VHAL.h>
#include <Stm32F1GpioSim.h>
#include <Adapter/Port/STM32/F1/GPIOAdapterF1.h>
#include <cstdio>


// Host tests of the F1 GPIO mode mapping: what LL_GPIO_Init receives for each mode, the AFIO clock and the EXTICR packing of an
// interrupt or event line, and the refusal of an alternate-function number, which the F1 does not have.


namespace {


int failures = 0;


void Check(bool condition, const char *expression, int line) {
	if (!condition) {
		failures++;
		std::fprintf(stderr, "TestGpioModesF1: line %d: check failed: %s\n", line, expression);
	}
}


#define GPIO_MODE_CHECK(condition) Check(static_cast<bool>(condition), #condition, __LINE__)


void ResetModel() {
	simExti = SimExti();
	simApb2Clocks = 0;
	simApb2ClockWrites = 0;
	simInitCalls = 0;
	simLastInit = LL_GPIO_InitTypeDef();
	simLastInitPort = nullptr;
	simLastPinMode = 0;
	simLastPinPull = 0;
	simPullWrites = 0;
}


// Returns true when the last LL_GPIO_Init call wrote the fields the test expects. The pull is the zero value of a pin without one,
// which LL_GPIO_Init does not read outside the input mode.
bool LastInitIs(uint32 mode, uint32 speed, uint32 outputType, uint32 pull) {
	return simInitCalls > 0 && simLastInit.Mode == mode && simLastInit.Speed == speed && simLastInit.OutputType == outputType
		&& simLastInit.Pull == pull;
}


void OutputModesMapToTheLl() {
	ResetModel();
	GPIOAdapterF1 io(GPIOB, 3);
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::Output, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Medium }) == ResultStatus::ok);
	GPIO_MODE_CHECK(LastInitIs(LL_GPIO_MODE_OUTPUT, LL_GPIO_SPEED_FREQ_MEDIUM, LL_GPIO_OUTPUT_PUSHPULL, LL_GPIO_PULL_DOWN));
	GPIO_MODE_CHECK(simLastInitPort == GPIOB);
	GPIO_MODE_CHECK(simLastInit.Pin == (1u << 3));

	ResetModel();
	GPIOAdapterF1 openDrain(GPIOB, 4);
	GPIO_MODE_CHECK(openDrain.SetParameters({ GPIOAdapterF1::Mode::OpenDrain, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(LastInitIs(LL_GPIO_MODE_OUTPUT, LL_GPIO_SPEED_FREQ_LOW, LL_GPIO_OUTPUT_OPENDRAIN, LL_GPIO_PULL_DOWN));
}


void VeryHighSpeedIsTheFiftyMegahertzSpeed() {
	ResetModel();
	GPIOAdapterF1 io(GPIOA, 5);
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::Output, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::VeryHigh }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simLastInit.Speed == LL_GPIO_SPEED_FREQ_HIGH);
}


void InputPullsMapToTheLl() {
	ResetModel();
	GPIOAdapterF1 up(GPIOA, 0);
	GPIO_MODE_CHECK(up.SetParameters({ GPIOAdapterF1::Mode::Input, GPIOAdapterF1::Pull::Up, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(LastInitIs(LL_GPIO_MODE_INPUT, LL_GPIO_SPEED_FREQ_LOW, LL_GPIO_OUTPUT_PUSHPULL, LL_GPIO_PULL_UP));

	ResetModel();
	GPIOAdapterF1 down(GPIOA, 1);
	GPIO_MODE_CHECK(down.SetParameters({ GPIOAdapterF1::Mode::Input, GPIOAdapterF1::Pull::Down, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simLastInit.Pull == LL_GPIO_PULL_DOWN);
}


void FloatingInputTakesNoPull() {
	// Pull::None is the floating input (CNF 01): the LL input mode with a pull would read as pull-down on the F1.
	ResetModel();
	GPIOAdapterF1 io(GPIOA, 7);
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::Input, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simLastInit.Mode == LL_GPIO_MODE_FLOATING);
}


void InterruptInputFollowsThePull() {
	ResetModel();
	GPIOAdapterF1 floating(GPIOA, 8);
	floating.interruptPeripheryInitialization = []() { return ResultStatus::ok; };
	GPIO_MODE_CHECK(floating.SetParameters({ GPIOAdapterF1::Mode::InterruptRising, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simLastPinMode == LL_GPIO_MODE_FLOATING);
	GPIO_MODE_CHECK(simPullWrites == 0);

	ResetModel();
	GPIOAdapterF1 pulled(GPIOA, 9);
	pulled.interruptPeripheryInitialization = []() { return ResultStatus::ok; };
	GPIO_MODE_CHECK(pulled.SetParameters({ GPIOAdapterF1::Mode::InterruptRising, GPIOAdapterF1::Pull::Up, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simLastPinMode == LL_GPIO_MODE_INPUT);
	GPIO_MODE_CHECK(simLastPinPull == LL_GPIO_PULL_UP);
	GPIO_MODE_CHECK(simPullWrites == 1);
}


void AlternateModesMapToTheLl() {
	ResetModel();
	GPIOAdapterF1 io(GPIOA, 9);
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::Alternate, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::High }) == ResultStatus::ok);
	GPIO_MODE_CHECK(LastInitIs(LL_GPIO_MODE_ALTERNATE, LL_GPIO_SPEED_FREQ_HIGH, LL_GPIO_OUTPUT_PUSHPULL, LL_GPIO_PULL_DOWN));

	// The open-drain alternate mode is the alternate mode with the open-drain output type, not an input.
	ResetModel();
	GPIOAdapterF1 openDrain(GPIOA, 10);
	GPIO_MODE_CHECK(openDrain.SetParameters({ GPIOAdapterF1::Mode::AlternateOpenDrain, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Medium }) == ResultStatus::ok);
	GPIO_MODE_CHECK(LastInitIs(LL_GPIO_MODE_ALTERNATE, LL_GPIO_SPEED_FREQ_MEDIUM, LL_GPIO_OUTPUT_OPENDRAIN, LL_GPIO_PULL_DOWN));
}


void AnalogModeMapsToTheLl() {
	ResetModel();
	GPIOAdapterF1 io(GPIOA, 2);
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::Analog, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simLastInit.Mode == LL_GPIO_MODE_ANALOG);
}


void AlternateInitRefusesAnAlternateNumber() {
	// The F1 has no per-pin alternate function: a number other than zero is refused before the LL is called.
	ResetModel();
	ResultStatus status = GPIOAdapterF1::AlternateInit({ GPIOA, 9, 3, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::High });
	GPIO_MODE_CHECK(status == ResultStatus::invalidParameter);
	GPIO_MODE_CHECK(simInitCalls == 0);
	GPIO_MODE_CHECK(simApb2Clocks == 0);

	ResetModel();
	status = GPIOAdapterF1::AlternateOpenDrainInit({ GPIOA, 9, 1, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::High });
	GPIO_MODE_CHECK(status == ResultStatus::invalidParameter);
	GPIO_MODE_CHECK(simInitCalls == 0);

	ResetModel();
	status = GPIOAdapterF1::AlternateInit({ GPIOA, 9, 0, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::High });
	GPIO_MODE_CHECK(status == ResultStatus::ok);
	GPIO_MODE_CHECK(simInitCalls == 1);
}


void GpioClockIsEnabledOnApb2() {
	ResetModel();
	GPIOAdapterF1 io(GPIOC, 13);
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::Output, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK((simApb2Clocks & LL_APB2_GRP1_PERIPH_GPIOC) != 0);
	GPIO_MODE_CHECK((simApb2Clocks & LL_APB2_GRP1_PERIPH_AFIO) == 0);
}


void InterruptRoutesTheLineThroughAfioBeforeTheEdgeIsSet() {
	// PB3 is line 3: the AFIO clock is on before the EXTICR write, and the port B field of AFIO_EXTICR1 (bits 15:12) is set.
	ResetModel();
	GPIOAdapterF1 io(GPIOB, 3);
	io.interruptPeripheryInitialization = []() { return ResultStatus::ok; };
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::InterruptRising, GPIOAdapterF1::Pull::Up, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK((simApb2Clocks & LL_APB2_GRP1_PERIPH_AFIO) != 0);
	GPIO_MODE_CHECK(((simExti.exticr[0] >> 12U) & 0xFU) == LL_GPIO_AF_EXTI_PORTB);
	GPIO_MODE_CHECK(simExti.imr == (1u << 3));
	GPIO_MODE_CHECK(simExti.rtsr == (1u << 3));
	GPIO_MODE_CHECK(simExti.ftsr == 0);
	GPIO_MODE_CHECK(simExti.emr == 0);
	GPIO_MODE_CHECK(simInitCalls == 0);
}


void InterruptOnLineThirteenUsesRegisterFour() {
	// PC13 is line 13: AFIO_EXTICR4 (index 3), field 1 (bits 7:4) holds the port C index 2.
	ResetModel();
	GPIOAdapterF1 io(GPIOC, 13);
	io.interruptPeripheryInitialization = []() { return ResultStatus::ok; };
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::InterruptRisingFalling, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(((simExti.exticr[3] >> 4U) & 0xFU) == LL_GPIO_AF_EXTI_PORTC);
	GPIO_MODE_CHECK(simExti.imr == (1u << 13));
	GPIO_MODE_CHECK(simExti.rtsr == (1u << 13));
	GPIO_MODE_CHECK(simExti.ftsr == (1u << 13));
}


void EventSetsTheEventMaskOnly() {
	ResetModel();
	GPIOAdapterF1 io(GPIOA, 4);
	io.eventPeripheryInitialization = []() { return ResultStatus::ok; };
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::EventFalling, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simExti.emr == (1u << 4));
	GPIO_MODE_CHECK(simExti.imr == 0);
	GPIO_MODE_CHECK(simExti.ftsr == (1u << 4));
	GPIO_MODE_CHECK(simExti.rtsr == 0);
}


void LineOwnedByAnotherPortIsRefused() {
	// Line 1 belongs to port B and is in use, so PA1 cannot take it.
	ResetModel();
	simExti.source[1] = LL_GPIO_AF_EXTI_PORTB;
	simExti.imr = 1u << 1;
	GPIOAdapterF1 io(GPIOA, 1);
	io.interruptPeripheryInitialization = []() { return ResultStatus::ok; };
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::InterruptRising, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::notAvailable);
	GPIO_MODE_CHECK(simExti.source[1] == LL_GPIO_AF_EXTI_PORTB);
	GPIO_MODE_CHECK(simExti.imr == (1u << 1));
}


void LeavingInterruptModeReleasesTheLine() {
	ResetModel();
	GPIOAdapterF1 io(GPIOA, 0);
	io.interruptPeripheryInitialization = []() { return ResultStatus::ok; };
	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::InterruptRising, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simExti.imr == 1u);

	GPIO_MODE_CHECK(io.SetParameters({ GPIOAdapterF1::Mode::Output, GPIOAdapterF1::Pull::None, GPIOAdapterF1::Speed::Low }) == ResultStatus::ok);
	GPIO_MODE_CHECK(simExti.imr == 0);
	GPIO_MODE_CHECK(simExti.rtsr == 0);
}


}


int main() {
	OutputModesMapToTheLl();
	VeryHighSpeedIsTheFiftyMegahertzSpeed();
	InputPullsMapToTheLl();
	FloatingInputTakesNoPull();
	InterruptInputFollowsThePull();
	AlternateModesMapToTheLl();
	AnalogModeMapsToTheLl();
	AlternateInitRefusesAnAlternateNumber();
	GpioClockIsEnabledOnApb2();
	InterruptRoutesTheLineThroughAfioBeforeTheEdgeIsSet();
	InterruptOnLineThirteenUsesRegisterFour();
	EventSetsTheEventMaskOnly();
	LineOwnedByAnotherPortIsRefused();
	LeavingInterruptModeReleasesTheLine();

	if (failures != 0) {
		std::fprintf(stderr, "TestGpioModesF1: %d check(s) failed\n", failures);
		return 1;
	}

	std::printf("TestGpioModesF1: all checks passed\n");
	return 0;
}
