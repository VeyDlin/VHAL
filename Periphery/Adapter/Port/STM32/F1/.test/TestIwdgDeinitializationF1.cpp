#include <VHAL.h>
#include <Stm32F1IwdgSim.h>
#include <Adapter/Port/STM32/F1/IWDGAdapterF1.h>
#include <cstdio>


// Host tests of the F1 IWDG Deinitialization(). The watchdog cannot be stopped, so the call returns notSupported, runs no hook
// and changes no state: the adapter keeps working and its hooks stay silent.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


IWDG_TypeDef regs;


// The call returns notSupported, neither hook runs, and the watchdog is still running afterwards: a reload still writes its key.
void TestDeinitializationIsNotSupportedAndKeepsRunning() {
	regs = IWDG_TypeDef{};
	simKeyWrites.clear();
	IWDGAdapterF1 iwdg(&regs);

	IWDGAdapterF1::Parameters parameters;
	parameters.minDeadlineMs = 1000;
	EXPECT(iwdg.SetParameters(parameters) == ResultStatus::ok);
	iwdg.Start();
	uint32 deadlineBefore = iwdg.GetDeadlineMs();

	int beforeCount = 0;
	int afterCount = 0;
	iwdg.beforePeripheryDeinitialization = [&beforeCount]() -> ResultStatus {
		beforeCount++;
		return ResultStatus::ok;
	};
	iwdg.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
		afterCount++;
		return ResultStatus::ok;
	};

	EXPECT(iwdg.Deinitialization() == ResultStatus::notSupported);
	EXPECT(beforeCount == 0);
	EXPECT(afterCount == 0);
	EXPECT(iwdg.GetDeadlineMs() == deadlineBefore);

	simKeyWrites.clear();
	iwdg.Reset();
	EXPECT(simKeyWrites.size() == 1 && simKeyWrites[0] == SimKeyReload);
	EXPECT(iwdg.SetParameters(parameters) == ResultStatus::ok);
}


}


int main() {
	TestDeinitializationIsNotSupportedAndKeepsRunning();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIwdgDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestIwdgDeinitializationF1: all checks passed\n");
	return 0;
}
