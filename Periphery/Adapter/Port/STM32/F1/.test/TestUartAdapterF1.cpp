#include <VHAL.h>
#include <Stm32F1UartSim.h>
#include <Adapter/Port/STM32/F1/UARTAdapterF1.h>
#include "UsartAdapterScenarios.h"
#include <cstdio>


// Host tests of the F1 USART adapter. The F1 has no 8x oversampling (RM0008, CR1 bit 15 is reserved), so an 8x request is refused
// before any register is written. The scenarios are the frame and wait checks of UsartAdapterScenarios.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestUartAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// CR1 bit 15, the 8x oversampling bit that the F1 does not have.
constexpr uint32 f1Over8Bit = 1U << 15;


void TestEightTimesOversamplingIsRefusedWithoutWrites() {
	USART_TypeDef regs{};
	UARTAdapterF1 uart(&regs);

	UARTAdapterF1::Parameters parameters;
	parameters.overSampling = UARTAdapterF1::OverSampling::B8;

	EXPECT(uart.SetParameters(parameters) == ResultStatus::notSupported);
	EXPECT(regs.CR1 == 0);
	EXPECT(regs.CR2 == 0);
	EXPECT(regs.CR3 == 0);
}


void TestSixteenTimesOversamplingIsAcceptedWithoutOver8() {
	USART_TypeDef regs{};
	UARTAdapterF1 uart(&regs);

	UARTAdapterF1::Parameters parameters;
	parameters.overSampling = UARTAdapterF1::OverSampling::B16;

	EXPECT(uart.SetParameters(parameters) == ResultStatus::ok);
	EXPECT((regs.CR1 & USART_CR1_UE) != 0);
	EXPECT((regs.CR1 & f1Over8Bit) == 0);
}


}


int main() {
	TestEightTimesOversamplingIsRefusedWithoutWrites();
	TestSixteenTimesOversamplingIsAcceptedWithoutOver8();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestUartAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	return UsartAdapterScenarios::RunUsartScenarios<UARTAdapterF1>("F1");
}
