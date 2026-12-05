#pragma once
// Host scenarios of the STM32 IWDG adapters (F1 and F4): the key sequence of Start() and Reset(), and the prescaler and reload
// that SetParameters() programs after the write-access key. A test includes VHAL.h, the register model
// (Common/.test/shim/Stm32IwdgSim.h) and its adapter, then calls RunIwdgScenarios<Adapter>(name).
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




// SetParameters() unlocks the registers with the write-access key, then writes the prescaler and the reload value.
template<typename Adapter>
inline void TestSetParametersProgramsPrescalerAndReload() {
	regs = IWDG_TypeDef{};
	simKeyWrites.clear();
	Adapter iwdg(&regs, 40000);

	typename Adapter::Parameters parameters;
	EXPECT(iwdg.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simKeyWrites.size() == 1);
	EXPECT_EQ(simKeyWrites.size() > 0 ? simKeyWrites[0] : 0, SimKeyEnableAccess);
	EXPECT_EQ(regs.PR, LL_IWDG_PRESCALER_4);
	EXPECT_EQ(regs.RLR, 4095);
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
	TestResetOnlyReloadsCounter<Adapter>();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestIwdgAdapter%s: %d check(s) failed\n", name, failureCount);
		return 1;
	}

	std::printf("TestIwdgAdapter%s: all checks passed\n", name);
	return 0;
}




}
