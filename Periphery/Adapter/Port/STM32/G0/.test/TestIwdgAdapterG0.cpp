#include <VHAL.h>
#include <Stm32G0IwdgSim.h>
#include <Adapter/Port/STM32/G0/IWDGAdapterG0.h>
#include <cstdio>


// Host tests of the G0 IWDG adapter: the start key sequence, and the deadline of the default configuration. The deadline is
// 4 x 2^PR x (RL + 1) / f, the formula of RM0008 section 19.4 for the same v1 peripheral. The G0 reference manual (RM0444) is not in
// this worktree, so the G0 formula is taken from that IP and is not yet checked against RM0444.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The default configuration is the 4 divider with the reload 4095 on the 32 kHz clock: 4 x 4096 / 32000 s = 512 ms.
void TestDefaultDeadlineIs512Ms() {
	IWDG_TypeDef regs{};
	IWDGAdapterG0 iwdg(&regs, 32000);

	EXPECT_EQ(iwdg.GetDeadlineMs(), 512);
}


// Start() writes the start key, and then reloads the counter with the reload key.
void TestStartWritesStartKeyThenReload() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IWDGAdapterG0 iwdg(&regs, 32000);

	iwdg.Start();
	EXPECT(simKeyWrites.size() == 2);
	EXPECT_EQ(simKeyWrites.size() > 0 ? simKeyWrites[0] : 0, SimKeyStart);
	EXPECT_EQ(simKeyWrites.size() > 1 ? simKeyWrites[1] : 0, SimKeyReload);
}


}


int main() {
	TestDefaultDeadlineIs512Ms();
	TestStartWritesStartKeyThenReload();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIwdgAdapterG0: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestIwdgAdapterG0: all checks passed\n");
	return 0;
}
