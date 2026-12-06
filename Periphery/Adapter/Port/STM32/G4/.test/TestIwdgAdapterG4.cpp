#include <VHAL.h>
#include <Stm32G4IwdgSim.h>
#include <Adapter/Port/STM32/G4/IWDGAdapterG4.h>
#include <cstdio>


// Host tests of the G4 IWDG adapter: the start key sequence, and the deadline of the default configuration. The deadline is
// 4 x 2^PR x (RL + 1) / f, the formula of RM0008 section 19.4 for the same v1 peripheral. The G4 reference manual (RM0440) is not in
// this worktree, so the G4 formula is taken from that IP and is not yet checked against RM0440.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The default configuration is the 4 divider with the reload 4095 on the 32 kHz clock: 4 x 4096 / 32000 s = 512 ms.
void TestDefaultDeadlineIs512Ms() {
	IWDG_TypeDef regs{};
	IWDGAdapterG4 iwdg(&regs, 32000);

	EXPECT_EQ(iwdg.GetDeadlineMs(), 512);
}


// Start() writes the start key, and then reloads the counter with the reload key.
void TestStartWritesStartKeyThenReload() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IWDGAdapterG4 iwdg(&regs, 32000);

	iwdg.Start();
	EXPECT(simKeyWrites.size() == 2);
	EXPECT_EQ(simKeyWrites.size() > 0 ? simKeyWrites[0] : 0, SimKeyStart);
	EXPECT_EQ(simKeyWrites.size() > 1 ? simKeyWrites[1] : 0, SimKeyReload);
}


// The state is readable by a derived class only: the test reads it through this probe.
class IwdgStateProbe: public IWDGAdapterG4 {
public:
	IwdgStateProbe(IWDG_TypeDef *iwdg, uint32 busClockHz): IWDGAdapterG4(iwdg, busClockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// The IWDG cannot be stopped once it runs, so Deinitialization() returns notSupported. It calls no hook, writes no register, and
// leaves the state as SetParameters() set it.
void TestDeinitializationIsNotSupportedAndChangesNothing() {
	IWDG_TypeDef regs{};
	IwdgStateProbe iwdg(&regs, 32000);
	int hookCount = 0;
	iwdg.beforePeripheryDeinitialization = [&hookCount]() -> ResultStatus {
		hookCount++;
		return ResultStatus::ok;
	};
	iwdg.afterPeripheryDeinitialization = [&hookCount]() -> ResultStatus {
		hookCount++;
		return ResultStatus::ok;
	};
	EXPECT(iwdg.SetParameters({}) == ResultStatus::ok);
	simKeyWrites.clear();
	uint32 prescalerBefore = regs.PR;
	uint32 reloadBefore = regs.RLR;

	EXPECT(iwdg.Deinitialization() == ResultStatus::notSupported);
	EXPECT_EQ(hookCount, 0);
	EXPECT(simKeyWrites.empty());
	EXPECT_EQ(regs.PR, prescalerBefore);
	EXPECT_EQ(regs.RLR, reloadBefore);
	EXPECT(iwdg.State() == IAdapter::PeripheryState::initialized);
}


}


int main() {
	TestDefaultDeadlineIs512Ms();
	TestStartWritesStartKeyThenReload();
	TestDeinitializationIsNotSupportedAndChangesNothing();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIwdgAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestIwdgAdapterG4: all checks passed\n");
	return 0;
}
