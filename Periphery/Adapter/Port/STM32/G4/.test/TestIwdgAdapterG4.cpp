#include <VHAL.h>
#include <Stm32G4IwdgSim.h>
#include <Adapter/Port/STM32/G4/IwdgAdapterG4.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 IWDG adapter: the deadline of the default configuration, the key sequence and the register values of the
// timing, the bounds of the parameters, and the waits on the update flags. The deadline is 4 x 2^PR x (RL + 1) / f, the formula
// of RM0008 section 19.4 for the same v1 peripheral. The G4 reference manual (RM0440) is not in this worktree, so the G4 formula is
// taken from that IP and is not yet checked against RM0440.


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


void ExpectKeys(const std::vector<uint32>& expected, int line) {
	if (simKeyWrites != expected) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgAdapterG4.cpp:%d: key writes differ: %zu written, %zu expected\n", line, simKeyWrites.size(), expected.size());
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The default configuration is the 4 divider with the reload 4095 on the 32 kHz clock: 4 x 4096 / 32000 s = 512 ms.
void TestDefaultDeadlineIs512Ms() {
	IWDG_TypeDef regs{};
	IwdgAdapterG4 iwdg(&regs, 32000);

	EXPECT_EQ(iwdg.GetDeadlineMs(), 512);
}


// Before Start() the parameters change the deadline and nothing else: no key is written and no register is set.
void TestParametersBeforeStartWriteNoRegister() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 32000);

	EXPECT(iwdg.SetParameters({1000}) == ResultStatus::ok);
	EXPECT(simKeyWrites.empty());
	EXPECT_EQ(regs.PR, 0);
	EXPECT_EQ(regs.RLR, 0);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 1000);
}


// Start() after SetParameters({1000}) writes the start key, the write-access key and the timing, then reloads the counter.
// 1000 ms at 32 kHz needs the divider 8 (PR 1) and the reload 3999: 8 x 4000 / 32000 s = 1000 ms.
void TestStartAppliesTheTiming() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 32000);
	EXPECT(iwdg.SetParameters({1000}) == ResultStatus::ok);

	iwdg.Start();
	ExpectKeys({SimKeyStart, SimKeyEnableAccess, SimKeyReload}, __LINE__);
	EXPECT_EQ(regs.PR, 1);
	EXPECT_EQ(regs.RLR, 3999);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 1000);
}


// Without parameters Start() keeps the reset timing of the part: PR 0 and RL 4095, so the deadline is 512 ms.
void TestStartWithoutParametersKeepsTheResetTiming() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 32000);

	iwdg.Start();
	ExpectKeys({SimKeyStart, SimKeyEnableAccess, SimKeyReload}, __LINE__);
	EXPECT_EQ(regs.PR, 0);
	EXPECT_EQ(regs.RLR, 4095);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 512);
}


// 1 ms at 32 kHz is the divider 4 with the reload 7: 4 x 8 / 32000 s = 1 ms.
void TestSmallestDeadline() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 32000);
	EXPECT(iwdg.SetParameters({1}) == ResultStatus::ok);

	iwdg.Start();
	EXPECT_EQ(regs.PR, 0);
	EXPECT_EQ(regs.RLR, 7);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 1);
}


// 32768 ms is the largest deadline at 32 kHz: PR 6 and RL 4095, 256 x 4096 / 32000 s. Above it the parameters are refused with
// invalidParameter, no key is written and the deadline stays as it was.
void TestLargestDeadline() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 32000);
	EXPECT(iwdg.SetParameters({32768}) == ResultStatus::ok);

	iwdg.Start();
	EXPECT_EQ(regs.PR, 6);
	EXPECT_EQ(regs.RLR, 4095);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 32768);

	simKeyWrites.clear();
	EXPECT(iwdg.SetParameters({32769}) == ResultStatus::invalidParameter);
	EXPECT(simKeyWrites.empty());
	EXPECT_EQ(iwdg.GetDeadlineMs(), 32768);
}


// A clock of zero has no deadline: the parameters are refused with invalidParameter and no key is written, and GetDeadlineMs()
// returns 0 instead of dividing by the clock.
void TestZeroClockIsRefused() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 0);

	EXPECT_EQ(iwdg.GetDeadlineMs(), 0);
	EXPECT(iwdg.SetParameters({}) == ResultStatus::invalidParameter);
	EXPECT(simKeyWrites.empty());
	EXPECT_EQ(iwdg.GetDeadlineMs(), 0);
}


// On a running watchdog SetParameters() writes the write-access key, the timing and then the reload key, so the new deadline
// starts from now. 2000 ms at 32 kHz is the divider 16 (PR 2) with the reload 3999.
void TestParametersOnARunningWatchdogApplyAndReload() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 32000);
	iwdg.Start();
	simKeyWrites.clear();

	EXPECT(iwdg.SetParameters({2000}) == ResultStatus::ok);
	ExpectKeys({SimKeyEnableAccess, SimKeyReload}, __LINE__);
	EXPECT_EQ(regs.PR, 2);
	EXPECT_EQ(regs.RLR, 3999);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 2000);
}


// The flags clear 100 ms after the write, which is slower than a 50 ms bound would allow. The bound of this port is the HAL's
// default timeout of 6145 ms, so the wait is accepted: the flags clear after 100 reads, and the timing is applied.
void TestSlowFlagsClearWithinTheVendorBound() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	IwdgAdapterG4 iwdg(&regs, 32000);
	iwdg.Start();

	regs.SR = 1U;
	simReadsUntilFlagsClear = 100;
	EXPECT(iwdg.SetParameters({2000}) == ResultStatus::ok);
	EXPECT_EQ(simReadsUntilFlagsClear, 0);
	EXPECT_EQ(regs.PR, 2);
	EXPECT_EQ(regs.RLR, 3999);
}


// The update flags never clear. Each flag read lets 1 ms of simulated time pass, so each wait ends after exactly its bound of
// 6145 ms: Start() runs two waits, 12290 ms in all, and returns. SetParameters() on the running watchdog reports timeout, and the
// timing and the reload are written anyway. The reload is the last key written in both cases.
void TestFlagsThatNeverClear() {
	IWDG_TypeDef regs{};
	simKeyWrites.clear();
	regs.SR = 1U;
	IwdgAdapterG4 iwdg(&regs, 32000);

	uint64 startMs = System::GetMs();
	iwdg.Start();
	EXPECT_EQ(System::GetMs() - startMs, 12290);
	ExpectKeys({SimKeyStart, SimKeyEnableAccess, SimKeyReload}, __LINE__);

	simKeyWrites.clear();
	EXPECT(iwdg.SetParameters({2000}) == ResultStatus::timeout);
	ExpectKeys({SimKeyEnableAccess, SimKeyReload}, __LINE__);
	EXPECT_EQ(regs.PR, 2);
	EXPECT_EQ(regs.RLR, 3999);
}


// The state is readable by a derived class only: the test reads it through this probe.
class IwdgStateProbe: public IwdgAdapterG4 {
public:
	IwdgStateProbe(IWDG_TypeDef *iwdg, uint32 busClockHz): IwdgAdapterG4(iwdg, busClockHz) { }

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


// TestFlagsThatNeverClear runs last: a wait that is not bounded runs into the step cap of the clock and aborts the run.
int main() {
	TestDefaultDeadlineIs512Ms();
	TestParametersBeforeStartWriteNoRegister();
	TestStartAppliesTheTiming();
	TestStartWithoutParametersKeepsTheResetTiming();
	TestSmallestDeadline();
	TestLargestDeadline();
	TestZeroClockIsRefused();
	TestParametersOnARunningWatchdogApplyAndReload();
	TestDeinitializationIsNotSupportedAndChangesNothing();
	TestSlowFlagsClearWithinTheVendorBound();
	TestFlagsThatNeverClear();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIwdgAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestIwdgAdapterG4: all checks passed\n");
	return 0;
}
