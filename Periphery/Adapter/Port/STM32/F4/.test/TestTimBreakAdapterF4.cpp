#include <VHAL.h>
#include <Stm32F4TimSim.h>
#include <Adapter/Port/STM32/F4/TIMAdapterF4.h>
#include <cstdio>


// Host tests of the F4 break and dead-time configuration of TIMAdapterF4.h. The dead-time generator follows RM0090 section 17.4.18
// (TIMx_BDTR, DTG[7:0]), and the dead-time clock tDTS is the timer kernel clock divided by CKD, from section 17.4.1 (CKD[1:0]). The
// lock rules follow LOCK[1:0] in section 17.4.18 and section 17.3.12. MOE is bit 15 of the same register, and no LOCK level covers it.
// The F4 timers have no break filter and no break 2 (section 17.4.18 lists no BKF or BK2 bits), so those requests are notSupported.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimBreakAdapterF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTimBreakAdapterF4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// At 8 MHz the dead-time clock is 125 ns with CKD = 1, so every step of the encoding is a whole number of nanoseconds. The manual's
// own example (section 17.4.18) uses the same 125 ns clock.
constexpr uint32 kernelClockHz = 8000000U;


// The adapter's dead-time and break state is read through the public getters and the simulated register only.
class TimBreakProbe: public TIMAdapterF4 {
public:
	TimBreakProbe(TIM_TypeDef *timer): TIMAdapterF4(timer, kernelClockHz) { }
};


void ResetSimulation() {
	simTim1 = TIM_TypeDef{};
	simTim2 = TIM_TypeDef{};
	simTim8 = TIM_TypeDef{};
	simTimDeInitCalls.clear();
	simTimDeInitFails = false;
	simTimBdtrWriteCount = 0;
}


TIMAdapterF4::Parameters ConfiguredParameters() {
	TIMAdapterF4::Parameters value;
	value.period = 1000;
	return value;
}


// The fields the F4 timer has, set away from their defaults. The dead time of 1000 ns is 8 ticks at 125 ns.
TIMAdapterF4::BreakAndDeadTimeParameters FullParameters() {
	TIMAdapterF4::BreakAndDeadTimeParameters value;
	value.deadTimeNs = 1000;
	value.breakEnable = true;
	value.breakPolarity = TIMAdapterF4::BreakPolarity::High;
	value.automaticOutput = true;
	value.offStateIdle = true;
	value.offStateRun = true;
	value.lockLevel = TIMAdapterF4::LockLevel::Off;
	return value;
}


// The BDTR word that FullParameters() writes with LOCK off: DTG = 8 at bits 7:0, BKE at 12, BKP at 13, AOE at 14, OSSI at 10 and
// OSSR at 11. MOE is not set by the configuration call.
constexpr uint32 fullWordWithoutLock = TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_AOE | TIM_BDTR_OSSI | TIM_BDTR_OSSR | 8U;


// The LOCK field of BDTR holds the level as a number: 0 is off, 1 is level 1, 2 is level 2 and 3 is level 3.
constexpr uint32 lockLevelOneBits = 1U << TIM_BDTR_LOCK_Pos;


TIMAdapterF4::OutputCompareParameters PwmChannelOne() {
	TIMAdapterF4::OutputCompareParameters compare;
	compare.channel = TIMAdapterF4::Channel::C1;
	compare.mode = TIMAdapterF4::OutputCompare::Pwm;
	compare.compare = 300;
	return compare;
}


// Each row is a requested dead time, the DTG value the manual gives for the rounded-up tick count, and the dead time that value
// decodes to. The rows are the four ranges of DTG[7:5] at their boundaries, and the first step above each range, at tDTS = 125 ns
// (the worked example of section 17.4.18): 0xx gives DT = DTG x tDTS up to DTG 127; 10x gives DT = (64 + DTG[5:0]) x 2 x tDTS from
// DTG 128; 110 gives (32 + DTG[4:0]) x 8 x tDTS from DTG 192; 111 gives (32 + DTG[4:0]) x 16 x tDTS from DTG 224, and its largest
// value is DTG 255 at 1008 ticks.
struct DeadTimeCase {
	uint32 requestedNs;
	uint32 expectedDtg;
	uint32 expectedNs;
};


const DeadTimeCase deadTimeCases[] = {
	{ 0U, 0U, 0U },
	{ 100U, 1U, 125U },
	{ 15875U, 127U, 15875U },
	{ 15876U, 128U, 16000U },
	{ 16000U, 128U, 16000U },
	{ 16001U, 129U, 16250U },
	{ 31750U, 191U, 31750U },
	{ 31751U, 192U, 32000U },
	{ 63000U, 223U, 63000U },
	{ 63001U, 224U, 64000U },
	{ 126000U, 255U, 126000U },
};


// Each request is rounded up to the next value the encoding can express, and the getter returns the value the timer keeps.
void TestDeadTimeRoundsUpAndDecodes() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	for(const DeadTimeCase &entry : deadTimeCases) {
		TIMAdapterF4::BreakAndDeadTimeParameters value;
		value.deadTimeNs = entry.requestedNs;
		EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::ok);
		EXPECT_EQ((simTim1.BDTR & TIM_BDTR_DTG), entry.expectedDtg);
		EXPECT_EQ(timer.GetDeadTimeNs(), entry.expectedNs);
	}
}


// The largest value is 126000 ns. One nanosecond more is outOfRange, is never clamped, and writes nothing.
void TestLargestDeadTimeAndOneNanosecondAboveIsRefused() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters largest;
	largest.deadTimeNs = 126000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(largest) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;
	EXPECT_EQ(before & TIM_BDTR_DTG, 255U);

	TIMAdapterF4::BreakAndDeadTimeParameters above;
	above.deadTimeNs = 126001U;
	simTimBdtrWriteCount = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(above) == ResultStatus::outOfRange);
	EXPECT_EQ(simTimBdtrWriteCount, 0U);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetDeadTimeNs(), 126000U);
}


// The dead-time clock is the kernel clock divided by CKD. 1000 ns is 8 ticks at CKD 1, 4 ticks at CKD 2 and 2 ticks at CKD 4, and a
// request that is not a multiple of tDTS rounds up to it: 125 ns at CKD 4 is one tick of 500 ns.
void TestCkdChangesDeadTimeClock() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters value;
	value.deadTimeNs = 1000U;

	simTim1.CR1 = 0U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 8U);
	EXPECT_EQ(timer.GetDeadTimeNs(), 1000U);

	simTim1.CR1 = LL_TIM_CLOCKDIVISION_DIV2;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 4U);
	EXPECT_EQ(timer.GetDeadTimeNs(), 1000U);

	simTim1.CR1 = LL_TIM_CLOCKDIVISION_DIV4;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 2U);
	EXPECT_EQ(timer.GetDeadTimeNs(), 1000U);

	TIMAdapterF4::BreakAndDeadTimeParameters small;
	small.deadTimeNs = 125U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(small) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 1U);
	EXPECT_EQ(timer.GetDeadTimeNs(), 500U);
}


// BDTR is written in one write with every field of the struct. A second call with no lock rewrites every field.
void TestAllFieldsWrittenOnceAndRewrittenWhenUnlocked() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	simTimBdtrWriteCount = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT_EQ(simTimBdtrWriteCount, 1U);
	EXPECT_EQ(simTim1.BDTR, fullWordWithoutLock);

	TIMAdapterF4::BreakAndDeadTimeParameters second;
	second.breakEnable = true;
	simTimBdtrWriteCount = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(second) == ResultStatus::ok);
	EXPECT_EQ(simTimBdtrWriteCount, 1U);
	EXPECT_EQ(simTim1.BDTR, TIM_BDTR_BKE);
}


// LOCK level 1 freezes DTG, BKE, BKP and AOE. A refused call leaves BDTR as it was. OSSI and OSSR are not frozen at this level, so
// they can still change.
void TestLockLevelOneFreezesDeadTimeAndBreakFields() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF4::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF4::BreakAndDeadTimeParameters changed = locked;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.breakEnable = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.breakPolarity = TIMAdapterF4::BreakPolarity::Low;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.automaticOutput = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.offStateIdle = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, before & ~TIM_BDTR_OSSI);
}


// LOCK level 2 adds OSSI and OSSR. LOCK level 3 adds nothing more to BDTR, so it also freezes both.
void TestLockLevelsTwoAndThreeFreezeOffStateBits() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF4::LockLevel::Level2;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF4::BreakAndDeadTimeParameters changed = locked;
	changed.offStateRun = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.offStateIdle = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	ResetSimulation();
	TimBreakProbe level3(TIM1);
	EXPECT(level3.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	locked.lockLevel = TIMAdapterF4::LockLevel::Level3;
	EXPECT(level3.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	before = simTim1.BDTR;

	changed = locked;
	changed.offStateRun = false;
	EXPECT(level3.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);
}


// A lock is set by the first BDTR write after reset. Once BDTR has been written with no lock, a lock asked for later is not taken,
// and the call returns error, and the lock field stays off.
void TestLockAskedAfterAnUnlockedWriteIsError() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF4::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF4::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 0U);
	EXPECT_EQ(simTim1.BDTR & ~TIM_BDTR_LOCK, before & ~TIM_BDTR_LOCK);
	EXPECT(timer.GetBreakAndDeadTimeParameters().lockLevel == TIMAdapterF4::LockLevel::Off);
}


// A PWM output compare writes MOE to BDTR, so it is a BDTR write with no lock. A lock asked for after it is not taken, and the call
// returns error.
void TestPwmFirstThenLockIsError() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigOutputCompareParameters({ PwmChannelOne() }) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	TIMAdapterF4::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF4::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 0U);
	EXPECT(timer.GetBreakAndDeadTimeParameters().lockLevel == TIMAdapterF4::LockLevel::Off);
}


// A lock that the register already holds, from before the adapter was constructed, freezes its fields for this adapter too. The
// call that would change DTG returns error and leaves BDTR as it was.
void TestLockSurvivesConstruction() {
	ResetSimulation();
	simTim1.BDTR = lockLevelOneBits | 8U;
	simTim1.bdtrWritten = true;
	uint32 before = simTim1.BDTR;

	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters changed;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().deadTimeNs == 0U);
}


// Break first, with a lock, then a PWM output compare: MOE is not in any lock level, so the output compare sets it, and the lock and
// the dead time stay as the break call set them.
void TestBreakFirstThenPwmWorks() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF4::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);

	EXPECT(timer.ConfigOutputCompareParameters({ PwmChannelOne() }) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, lockLevelOneBits);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 8U);

	TIMAdapterF4::BreakAndDeadTimeParameters changed = locked;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 8U);
}


// TIM2 is a general purpose timer with no BDTR, so the call returns notSupported and writes nothing.
void TestTimerWithoutBreakIsNotSupported() {
	ResetSimulation();
	TimBreakProbe timer(TIM2);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters value;
	value.breakEnable = true;
	simTimBdtrWriteCount = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::notSupported);
	EXPECT_EQ(simTimBdtrWriteCount, 0U);
	EXPECT_EQ(simTim2.BDTR, 0U);
	EXPECT(timer.GetBreakAndDeadTimeParameters().breakEnable == false);
}


// The F4 timers have no break filter and no break 2. A nonzero filter, or break 2 with its enable or its filter, returns notSupported,
// writes nothing, and is not stored.
void TestFilterAndBreak2AreNotSupportedOnF4() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF4::BreakAndDeadTimeParameters filtered = FullParameters();
	filtered.breakFilter = 3;
	simTimBdtrWriteCount = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(filtered) == ResultStatus::notSupported);
	EXPECT_EQ(simTimBdtrWriteCount, 0U);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().breakFilter, 0U);

	TIMAdapterF4::BreakAndDeadTimeParameters withBreak2 = FullParameters();
	withBreak2.break2Enable = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(withBreak2) == ResultStatus::notSupported);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().break2Enable == false);

	TIMAdapterF4::BreakAndDeadTimeParameters withBreak2Filter = FullParameters();
	withBreak2Filter.break2Filter = 1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(withBreak2Filter) == ResultStatus::notSupported);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().break2Filter, 0U);
}


// The main output is set last, by the call itself, and a call without it keeps MOE that was already set. A refused call sets nothing.
void TestMainOutputSetsMoeLast() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters on;
	on.breakEnable = true;
	on.mainOutput = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(on) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	TIMAdapterF4::BreakAndDeadTimeParameters off;
	off.breakEnable = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(off) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	ResetSimulation();
	TimBreakProbe locked(TIM1);
	EXPECT(locked.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	TIMAdapterF4::BreakAndDeadTimeParameters lockedValue = FullParameters();
	lockedValue.lockLevel = TIMAdapterF4::LockLevel::Level1;
	lockedValue.mainOutput = false;
	EXPECT(locked.ConfigBreakAndDeadTimeParameters(lockedValue) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);

	TIMAdapterF4::BreakAndDeadTimeParameters refused = lockedValue;
	refused.deadTimeNs = 2000U;
	refused.mainOutput = true;
	EXPECT(locked.ConfigBreakAndDeadTimeParameters(refused) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);
}


// Deinitialization() clears MOE before the reset, so the outputs leave their on state even when the reset is refused. MOE is in no LOCK
// level, so this holds with a lock set. A refused reset returns error and keeps the adapter initialized, so the reset is retried.
void TestDeinitializationClearsMoeBeforeReset() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters on = FullParameters();
	on.lockLevel = TIMAdapterF4::LockLevel::Level1;
	on.mainOutput = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(on) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	simTimDeInitFails = true;
	EXPECT(timer.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);

	simTimDeInitFails = false;
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simTimDeInitCalls.size(), 2U);
	EXPECT_EQ(simTim1.BDTR, 0U);
}


// With no kernel clock the dead time cannot be converted, so a nonzero request is refused before anything is written, and the set
// stored before it stays. A zero dead time needs no clock and is accepted.
void TestZeroKernelClockRefusesNonzeroDeadTime() {
	ResetSimulation();
	TIMAdapterF4 timer(TIM1, 0U);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF4::BreakAndDeadTimeParameters previous;
	previous.breakEnable = true;
	previous.deadTimeNs = 0U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(previous) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF4::BreakAndDeadTimeParameters refused;
	refused.breakEnable = false;
	refused.deadTimeNs = 100U;
	simTimBdtrWriteCount = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(refused) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTimBdtrWriteCount, 0U);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().breakEnable == true);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().deadTimeNs, 0U);

	TIMAdapterF4::BreakAndDeadTimeParameters zero;
	zero.breakEnable = true;
	zero.deadTimeNs = 0U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(zero) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 0U);
}


// With MOE clear, Deinitialization() makes no BDTR write, so the LOCK bits are not frozen by the call. The write is counted by the
// shim, which counts every BDTR write, and the counter is reset just before the call.
void TestDeinitializationWithMoeClearDoesNotWriteBdtr() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) == 0U);

	simTimBdtrWriteCount = 0;
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simTimBdtrWriteCount, 0U);
	EXPECT_EQ(simTimDeInitCalls.size(), 1U);
}


// After Deinitialization() the call returns noInit. A filter above 15, a break 2 filter above 15 and a lock level outside the enum
// return invalidParameter, and none of them stores or writes anything.
void TestRefusalsBeforeStoring() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	uint32 afterReset = simTim1.BDTR;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::noInit);
	EXPECT_EQ(simTim1.BDTR, afterReset);

	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF4::BreakAndDeadTimeParameters filter = FullParameters();
	filter.breakFilter = 16;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(filter) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);

	TIMAdapterF4::BreakAndDeadTimeParameters break2Filter = FullParameters();
	break2Filter.break2Filter = 16;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(break2Filter) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);

	TIMAdapterF4::BreakAndDeadTimeParameters lock = FullParameters();
	lock.lockLevel = static_cast<TIMAdapterF4::LockLevel>(4);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(lock) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().lockLevel == TIMAdapterF4::LockLevel::Off);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().deadTimeNs, 1000U);
}


}


int main() {
	TestDeadTimeRoundsUpAndDecodes();
	TestLargestDeadTimeAndOneNanosecondAboveIsRefused();
	TestCkdChangesDeadTimeClock();
	TestAllFieldsWrittenOnceAndRewrittenWhenUnlocked();
	TestLockLevelOneFreezesDeadTimeAndBreakFields();
	TestLockLevelsTwoAndThreeFreezeOffStateBits();
	TestLockAskedAfterAnUnlockedWriteIsError();
	TestPwmFirstThenLockIsError();
	TestLockSurvivesConstruction();
	TestBreakFirstThenPwmWorks();
	TestTimerWithoutBreakIsNotSupported();
	TestFilterAndBreak2AreNotSupportedOnF4();
	TestMainOutputSetsMoeLast();
	TestDeinitializationClearsMoeBeforeReset();
	TestRefusalsBeforeStoring();
	TestZeroKernelClockRefusesNonzeroDeadTime();
	TestDeinitializationWithMoeClearDoesNotWriteBdtr();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTimBreakAdapterF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestTimBreakAdapterF4: all checks passed\n");
	return 0;
}
