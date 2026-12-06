#pragma once
// Host scenarios of the STM32F1 IWDG adapter: the key sequence of Start() and Reset(), and the prescaler and reload that
// SetParameters() programs after the write-access key, with the RM0008 timeout formula (section 19.4, Table 96). A test includes
// VHAL.h, the register model (shim/Stm32F1IwdgSim.h) and its adapter, then calls RunIwdgScenarios<Adapter>(name).
#include <cstdio>
#include <vector>


namespace IwdgAdapterScenarios {




inline int failureCount = 0;
inline const char* scenarioName = "";


inline void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgAdapter%s: line %d: check failed: %s\n", scenarioName, line, expression);
	}
}


inline void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestIwdgAdapter%s: line %d: %s is %llu, expected %llu\n", scenarioName, line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


inline IWDG_TypeDef regs;




// Start() sets the start key, and then reloads the counter with the reload key. The key log holds exactly those two writes.
template<typename Adapter>
inline void TestStartWritesStartKeyThenReload() {
	regs = IWDG_TypeDef{};
	simKeyWrites.clear();
	Adapter iwdg(&regs, 40000);

	iwdg.Start();
	EXPECT(simKeyWrites.size() == 2);
	EXPECT_EQ(simKeyWrites.size() > 0 ? simKeyWrites[0] : 0, SimKeyStart);
	EXPECT_EQ(simKeyWrites.size() > 1 ? simKeyWrites[1] : 0, SimKeyReload);
}




// SetParameters() unlocks the registers with the write-access key, then writes the prescaler and the reload value. The timeout is
// 4 x 2^PR x (RL + 1) / f. At 40 kHz a 1000 ms minimum is the first prescaler whose table maximum reaches it, /16 (PR 2):
// RL = 2499 gives 4 x 4 x 2500 / 40000 s = 1000 ms.
template<typename Adapter>
inline void TestSetParametersProgramsPrescalerAndReload() {
	regs = IWDG_TypeDef{};
	simKeyWrites.clear();
	Adapter iwdg(&regs, 40000);

	typename Adapter::Parameters parameters;
	parameters.minDeadlineMs = 1000;
	EXPECT(iwdg.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simKeyWrites.size() == 1);
	EXPECT_EQ(simKeyWrites.size() > 0 ? simKeyWrites[0] : 0, SimKeyEnableAccess);
	EXPECT_EQ(regs.PR, 2);
	EXPECT_EQ(regs.RLR, 2499);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 1000);
}




// A minimum of 1 ms at 40 kHz is the shortest timeout: /4 with RL = 9 gives 4 x 10 / 40000 s = 1 ms.
template<typename Adapter>
inline void TestShortestMinimumUsesDivideByFour() {
	regs = IWDG_TypeDef{};
	Adapter iwdg(&regs, 40000);

	typename Adapter::Parameters parameters;
	parameters.minDeadlineMs = 1;
	EXPECT(iwdg.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(regs.PR, 0);
	EXPECT_EQ(regs.RLR, 9);
	EXPECT_EQ(iwdg.GetDeadlineMs(), 1);
}




// The table maximum at /256 with RL = 0xFFF is 26214.4 ms. A 26214 ms minimum is met by PR 6 with RL 4095, and the deadline is
// rounded up to 26215 ms, so it is never below the minimum.
template<typename Adapter>
inline void TestMinimumAtTableMaximumUsesLastPrescaler() {
	regs = IWDG_TypeDef{};
	Adapter iwdg(&regs, 40000);

	typename Adapter::Parameters parameters;
	parameters.minDeadlineMs = 26214;
	EXPECT(iwdg.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(regs.PR, 6);
	EXPECT_EQ(regs.RLR, 4095);
	EXPECT(iwdg.GetDeadlineMs() >= 26214);
}




// A minimum above the table maximum (26214.4 ms at 40 kHz) cannot be met. SetParameters() refuses it and writes no register.
template<typename Adapter>
inline void TestMinimumAboveTableMaximumIsRefused() {
	regs = IWDG_TypeDef{};
	simKeyWrites.clear();
	Adapter iwdg(&regs, 40000);

	typename Adapter::Parameters parameters;
	parameters.minDeadlineMs = 26215;
	EXPECT(iwdg.SetParameters(parameters) == ResultStatus::invalidParameter);
	EXPECT(simKeyWrites.empty());
	EXPECT_EQ(regs.PR, 0);
	EXPECT_EQ(regs.RLR, 0);
}




// Reset() only reloads the counter: one reload key, and the prescaler and reload registers are left as they were.
template<typename Adapter>
inline void TestResetOnlyReloadsCounter() {
	regs = IWDG_TypeDef{};
	Adapter iwdg(&regs, 40000);
	simKeyWrites.clear();

	iwdg.Reset();
	EXPECT(simKeyWrites.size() == 1);
	EXPECT_EQ(simKeyWrites.size() > 0 ? simKeyWrites[0] : 0, SimKeyReload);
	EXPECT_EQ(regs.PR, 0);
	EXPECT_EQ(regs.RLR, 0);
}




template<typename Adapter>
int RunIwdgScenarios(const char* name) {
	scenarioName = name;
	failureCount = 0;

	TestStartWritesStartKeyThenReload<Adapter>();
	TestSetParametersProgramsPrescalerAndReload<Adapter>();
	TestShortestMinimumUsesDivideByFour<Adapter>();
	TestMinimumAtTableMaximumUsesLastPrescaler<Adapter>();
	TestMinimumAboveTableMaximumIsRefused<Adapter>();
	TestResetOnlyReloadsCounter<Adapter>();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIwdgAdapter%s: %d check(s) failed\n", name, failureCount);
		return 1;
	}

	std::printf("TestIwdgAdapter%s: all checks passed\n", name);
	return 0;
}




}
