#include <VHAL.h>
#include <Stm32F4I2sSim.h>
#include <Adapter/Port/STM32/F4/I2SAdapterF4.h>
#include <cstdio>


// Host tests for the wait of the F4 I2S adapter's sync transmit. The wait for the transmit register runs out its timeout in
// ticks, and it ends at once when the flag is set. The register model is in shim/Stm32F4I2sSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestI2SAdapterF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestI2SAdapterF4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


SPI_TypeDef regs;


// The transmit register never empties, so the wait for it runs out the timeout and the word is not written. The tick moved by
// at least the timeout, which the wait counted in flag reads.
void TestTransmitWaitTimesOut() {
	regs = SPI_TypeDef{};
	I2SAdapterF4 i2s(&regs);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0x1234 };
	uint64 begin = System::GetTick();
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
	EXPECT_EQ(regs.DR, 0);
}


// The transmit register is empty and the block is idle, so the word goes out and the wait ends with ok.
void TestTransmitCompletesWhenFlagsAreSet() {
	regs = SPI_TypeDef{};
	regs.SR = SPI_SR_TXE;
	I2SAdapterF4 i2s(&regs);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0x1234 };
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::ok);
	EXPECT_EQ(regs.DR, 0x1234);
}


// The transmit register empties, so the word is written, but the block stays busy after it. The wait for the block to go idle
// runs out its timeout.
void TestTransmitWaitForIdleBlockTimesOut() {
	regs = SPI_TypeDef{};
	regs.SR = SPI_SR_TXE | SPI_SR_BSY;
	I2SAdapterF4 i2s(&regs);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0x1234 };
	uint64 begin = System::GetTick();
	EXPECT(i2s.Transmit(word, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


// An adapter set to receive, so the receive wait is the one a read takes.
class ReceiveAdapter : public I2SAdapterF4 {
public:
	ReceiveAdapter(SPI_TypeDef *i2s): I2SAdapterF4(i2s) {
		parameters.direction = Direction::Rx;
	}
};


// No word arrives, so the wait for the receive register runs out its timeout and the read gives up.
void TestReceiveWaitTimesOut() {
	regs = SPI_TypeDef{};
	ReceiveAdapter i2s(&regs);
	i2s.SetTimeout(20);

	uint16 word[1] = { 0 };
	uint64 begin = System::GetTick();
	EXPECT(i2s.Receive(word, 1) == ResultStatus::timeout);
	EXPECT(System::GetTick() - begin >= 20);
}


}


int main() {
	TestTransmitWaitTimesOut();
	TestTransmitCompletesWhenFlagsAreSet();
	TestTransmitWaitForIdleBlockTimesOut();
	TestReceiveWaitTimesOut();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestI2SAdapterF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestI2SAdapterF4: all checks passed\n");
	return 0;
}
