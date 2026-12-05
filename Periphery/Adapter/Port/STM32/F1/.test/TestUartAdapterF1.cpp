#include <VHAL.h>
#include <Stm32UsartSim.h>
#include <Adapter/Port/STM32/F1/UARTAdapterF1.h>
#include <UsartAdapterScenarios.h>
#include <cstdio>


// Host tests of the F1 UART adapter. The frame and wait scenarios are shared with the F4 adapter. The F1 USART has no 8x
// oversampling bit, so its checks are here: the setting is refused, and no register is written.


namespace {


int f1Failures = 0;


void Check(bool condition, const char* expression, int line) {
	if (!condition) {
		f1Failures++;
		std::fprintf(stderr, "TestUartAdapterF1: line %d: check failed: %s\n", line, expression);
	}
}


#define F1_CHECK(condition) Check(static_cast<bool>(condition), #condition, __LINE__)


void TestEightTimesOversamplingIsRefusedWithoutWrites() {
	USART_TypeDef regs = USART_TypeDef{};
	UARTAdapterF1 uart(&regs);

	UARTAdapterF1::Parameters parameters;
	parameters.overSampling = UARTAdapterF1::OverSampling::B8;

	F1_CHECK(uart.SetParameters(parameters) == ResultStatus::notSupported);
	F1_CHECK(regs.CR1 == 0);
	F1_CHECK(regs.CR2 == 0);
	F1_CHECK(regs.CR3 == 0);
	F1_CHECK(uart.GetParameters().overSampling == UARTAdapterF1::OverSampling::B16);
}


void TestSixteenTimesOversamplingIsAccepted() {
	USART_TypeDef regs = USART_TypeDef{};
	UARTAdapterF1 uart(&regs);

	UARTAdapterF1::Parameters parameters;
	parameters.overSampling = UARTAdapterF1::OverSampling::B16;

	F1_CHECK(uart.SetParameters(parameters) == ResultStatus::ok);
	F1_CHECK((regs.CR1 & USART_CR1_OVER8) == 0);
	F1_CHECK((regs.CR1 & USART_CR1_UE) != 0);
}


}


int main() {
	TestEightTimesOversamplingIsRefusedWithoutWrites();
	TestSixteenTimesOversamplingIsAccepted();

	int scenarioStatus = UsartAdapterScenarios::RunUsartScenarios<UARTAdapterF1>("F1");

	if (f1Failures != 0) {
		std::fprintf(stderr, "TestUartAdapterF1: %d F1-only check(s) failed\n", f1Failures);
		return 1;
	}

	std::printf("TestUartAdapterF1: F1-only checks passed\n");
	return scenarioStatus;
}
