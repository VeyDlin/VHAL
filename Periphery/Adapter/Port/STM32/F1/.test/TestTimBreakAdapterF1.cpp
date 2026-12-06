#include <VHAL.h>
#include <Stm32F1TimSim.h>
#include <Adapter/Port/STM32/F1/TIMAdapterF1.h>
#include <cstdio>


// Host tests of the F1 break and dead-time configuration of TIMAdapterF1.h. The dead-time generator follows RM0008 section 14.4.18
// (TIMx_BDTR, DTG[7:0]), and the dead-time clock tDTS is the timer kernel clock divided by CKD, from section 14.4.1 (CKD[1:0]). The
// lock rules follow LOCK[1:0] in section 14.4.18, and MOE is bit 15 of the same register. The part has no break filter and no break 2,
// so a nonzero filter and break 2 are refused.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimBreakAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTimBreakAdapterF1.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// At 8 MHz the dead-time clock is 125 ns with CKD = 1, so every step of the encoding is a whole number of nanoseconds.
constexpr uint32 kernelClockHz = 8000000U;


void ResetSimulation() {
	simTim1 = TIM_TypeDef{};
	simTim2 = TIM_TypeDef{};
	simTim6 = TIM_TypeDef{};
	simTim8 = TIM_TypeDef{};
	SimResetTimDeInit();
}


TIMAdapterF1::Parameters ConfiguredParameters() {
	TIMAdapterF1::Parameters value;
	value.period = 1000;
	return value;
}


// Every field the F1 part has is set away from its default. The dead time of 1000 ns is 8 ticks at 125 ns.
TIMAdapterF1::BreakAndDeadTimeParameters FullParameters() {
	TIMAdapterF1::BreakAndDeadTimeParameters value;
	value.deadTimeNs = 1000;
	value.breakEnable = true;
	value.breakPolarity = TIMAdapterF1::BreakPolarity::High;
	value.lockLevel = TIMAdapterF1::LockLevel::Off;
	value.automaticOutput = true;
	value.offStateIdle = true;
	value.offStateRun = true;
	return value;
}


// The BDTR word that FullParameters() writes with LOCK off: DTG = 8 at bits 7:0, BKE at 12, BKP at 13, AOE at 14, OSSI at 10 and
// OSSR at 11. MOE is not set by the configuration call.
constexpr uint32 fullWordWithoutLock = TIM_BDTR_BKE | TIM_BDTR_BKP | TIM_BDTR_AOE | TIM_BDTR_OSSI | TIM_BDTR_OSSR | 8U;


// Each row is a requested dead time, the DTG value the manual gives for the rounded-up tick count, and the dead time that value
// decodes to. The rows are the four ranges of DTG[7:5] at their boundaries, and the first step above each range, at tDTS = 125 ns:
// 0xx gives DT = DTG x tDTS up to DTG 127; 10x gives DT = (64 + DTG[5:0]) x 2 x tDTS from DTG 128; 110 gives (32 + DTG[4:0]) x 8 x tDTS
// from DTG 192; 111 gives (32 + DTG[4:0]) x 16 x tDTS from DTG 224, and its largest value is DTG 255 at 1008 ticks (RM0008 14.4.18).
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
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	for(const DeadTimeCase &entry : deadTimeCases) {
		TIMAdapterF1::BreakAndDeadTimeParameters value;
		value.deadTimeNs = entry.requestedNs;
		EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::ok);
		EXPECT_EQ((simTim1.BDTR & TIM_BDTR_DTG), entry.expectedDtg);
		EXPECT_EQ(timer.GetDeadTimeNs(), entry.expectedNs);
	}
}


// The largest value is 126000 ns. One nanosecond more is outOfRange, is never clamped, and writes nothing.
void TestLargestDeadTimeAndOneNanosecondAboveIsRefused() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters largest;
	largest.deadTimeNs = 126000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(largest) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;
	EXPECT_EQ(before & TIM_BDTR_DTG, 255U);

	TIMAdapterF1::BreakAndDeadTimeParameters above;
	above.deadTimeNs = 126001U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(above) == ResultStatus::outOfRange);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetDeadTimeNs(), 126000U);
}


// The dead-time clock is the kernel clock divided by CKD. 1000 ns is 8 ticks at CKD 1, 4 ticks at CKD 2 and 2 ticks at CKD 4, and a
// request that is not a multiple of tDTS rounds up to it: 125 ns at CKD 4 is one tick of 500 ns.
void TestCkdChangesDeadTimeClock() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters value;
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

	TIMAdapterF1::BreakAndDeadTimeParameters small;
	small.deadTimeNs = 125U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(small) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 1U);
	EXPECT_EQ(timer.GetDeadTimeNs(), 500U);
}


// BDTR is written in one write with every field of the part. A second call with no lock rewrites every field.
void TestAllFieldsWrittenOnceAndRewrittenWhenUnlocked() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, fullWordWithoutLock);

	TIMAdapterF1::BreakAndDeadTimeParameters second;
	second.breakEnable = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(second) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, TIM_BDTR_BKE);
}


// LOCK level 1 freezes DTG, BKE, BKP and AOE. A refused call leaves BDTR as it was. OSSI and OSSR are not frozen at this level,
// so they can still change (RM0008 14.4.18, LOCK[1:0]).
void TestLockLevelOneFreezesDeadTimeAndBreakFields() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF1::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF1::BreakAndDeadTimeParameters changed = locked;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.breakEnable = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.breakPolarity = TIMAdapterF1::BreakPolarity::Low;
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
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF1::LockLevel::Level2;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF1::BreakAndDeadTimeParameters changed = locked;
	changed.offStateRun = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.offStateIdle = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	ResetSimulation();
	TIMAdapterF1 level3(TIM1, kernelClockHz);
	EXPECT(level3.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	locked.lockLevel = TIMAdapterF1::LockLevel::Level3;
	EXPECT(level3.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	before = simTim1.BDTR;

	changed = locked;
	changed.offStateRun = false;
	EXPECT(level3.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);
}


// The LOCK bits can be written only once after the reset (RM0008 14.4.18, bits 9:8). A lock asked for after an unlocked write is
// not taken, the readback differs, and the call returns error with the register unchanged.
void TestLockCannotBeSetAfterAnEarlierWrite() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF1::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF1::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().lockLevel == TIMAdapterF1::LockLevel::Off);
}


// The first write of BDTR can set the lock. A lock set by the first write is kept, and a locked register cannot be unlocked.
void TestFirstWriteSetsLockAndLockCannotBeUnlocked() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF1::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 1U << TIM_BDTR_LOCK_Pos);

	TIMAdapterF1::BreakAndDeadTimeParameters unlock = FullParameters();
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(unlock) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 1U << TIM_BDTR_LOCK_Pos);
}


// PWM configured first writes MOE to BDTR, which freezes LOCK at 0. A lock asked for afterwards returns error, and the lock is not
// silently dropped.
void TestPwmBeforeLockIsAnError() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::OutputCompareParameters compare;
	compare.channel = TIMAdapterF1::Channel::C1;
	compare.mode = TIMAdapterF1::OutputCompare::Pwm;
	EXPECT(timer.ConfigOutputCompareParameters({ compare }) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;
	EXPECT_EQ(before & TIM_BDTR_MOE, TIM_BDTR_MOE);

	TIMAdapterF1::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF1::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 0U);
	// Before a lock is set nothing is frozen, so the fields asked for are written with MOE kept. Only the LOCK bits are not taken.
	EXPECT_EQ(simTim1.BDTR, before | fullWordWithoutLock);
}


// A break set first keeps its fields when PWM sets MOE afterwards, and a lock set first keeps LOCK when PWM is configured later.
void TestBreakOrLockBeforePwmWorks() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);

	TIMAdapterF1::OutputCompareParameters compare;
	compare.channel = TIMAdapterF1::Channel::C1;
	compare.mode = TIMAdapterF1::OutputCompare::Pwm;
	EXPECT(timer.ConfigOutputCompareParameters({ compare }) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, TIM_BDTR_MOE);
	EXPECT_EQ(simTim1.BDTR & (TIM_BDTR_BKE | TIM_BDTR_DTG), TIM_BDTR_BKE | 8U);

	ResetSimulation();
	TIMAdapterF1 locking(TIM1, kernelClockHz);
	EXPECT(locking.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	TIMAdapterF1::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterF1::LockLevel::Level1;
	EXPECT(locking.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	EXPECT(locking.ConfigOutputCompareParameters({ compare }) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 1U << TIM_BDTR_LOCK_Pos);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, TIM_BDTR_MOE);
}


// A lock set before the adapter was constructed, with no reset in between, still refuses a change of a locked field.
void TestLockSurvivesFromBeforeConstruction() {
	ResetSimulation();
	SimTimWriteBDTR(&simTim1, fullWordWithoutLock | (1U << TIM_BDTR_LOCK_Pos));
	uint32 before = simTim1.BDTR;

	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters changed = FullParameters();
	changed.lockLevel = TIMAdapterF1::LockLevel::Level1;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);
}


// TIM2 and TIM6 have no break input, so the call returns notSupported and writes nothing.
void TestTimerWithoutBreakIsNotSupported() {
	ResetSimulation();
	TIMAdapterF1 general(TIM2, kernelClockHz);
	EXPECT(general.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters value;
	value.breakEnable = true;
	EXPECT(general.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::notSupported);
	EXPECT_EQ(simTim2.BDTR, 0U);

	TIMAdapterF1 basic(TIM6, kernelClockHz);
	EXPECT(basic.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(basic.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::notSupported);
	EXPECT_EQ(simTim6.BDTR, 0U);
}


// TIM8 is an advanced timer of the high-density part, so it takes the break and dead time the same way as TIM1.
void TestTim8TakesBreakAndDeadTime() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM8, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT_EQ(simTim8.BDTR, fullWordWithoutLock);
	EXPECT_EQ(timer.GetDeadTimeNs(), 1000U);
}


// The part has no break filter and no break 2. A nonzero break filter, a break 2 and a break 2 filter return notSupported, and
// nothing is written or stored. A filter above 15 is refused before the port, as invalidParameter.
void TestFilterAndBreak2AreNotSupported() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters filtered;
	filtered.breakFilter = 3;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(filtered) == ResultStatus::notSupported);

	TIMAdapterF1::BreakAndDeadTimeParameters break2;
	break2.break2Enable = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(break2) == ResultStatus::notSupported);

	TIMAdapterF1::BreakAndDeadTimeParameters break2Filter;
	break2Filter.break2Filter = 1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(break2Filter) == ResultStatus::notSupported);

	EXPECT_EQ(simTim1.BDTR, 0U);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().breakFilter, 0U);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().break2Filter, 0U);
	EXPECT(timer.GetBreakAndDeadTimeParameters().break2Enable == false);

	TIMAdapterF1::BreakAndDeadTimeParameters tooLarge;
	tooLarge.breakFilter = 16;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(tooLarge) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, 0U);
}


// The main output is set last, by the call itself, and a call without it keeps MOE that was already set. A refused call sets nothing.
void TestMainOutputSetsMoeLast() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters on;
	on.breakEnable = true;
	on.mainOutput = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(on) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	TIMAdapterF1::BreakAndDeadTimeParameters off;
	off.breakEnable = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(off) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	ResetSimulation();
	TIMAdapterF1 locked(TIM1, kernelClockHz);
	EXPECT(locked.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	TIMAdapterF1::BreakAndDeadTimeParameters lockedValue = FullParameters();
	lockedValue.lockLevel = TIMAdapterF1::LockLevel::Level1;
	lockedValue.mainOutput = false;
	EXPECT(locked.ConfigBreakAndDeadTimeParameters(lockedValue) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);

	TIMAdapterF1::BreakAndDeadTimeParameters refused = lockedValue;
	refused.deadTimeNs = 2000U;
	refused.mainOutput = true;
	EXPECT(locked.ConfigBreakAndDeadTimeParameters(refused) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);
}


// Deinitialization clears MOE before the timer reset, so the outputs leave their on state. The lock set before it still refuses a
// change afterwards, because the manual says the LOCK bits last until the next reset (RM0008 14.4.18).
void TestDeinitializationClearsMoeBeforeResetAndKeepsLock() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters on = FullParameters();
	on.mainOutput = true;
	on.lockLevel = TIMAdapterF1::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(on) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	SimResetTimDeInit();
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simTimDeInitCalls, 1U);
	EXPECT(simTimDeInitMainOutputEnable == false);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);

	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	TIMAdapterF1::BreakAndDeadTimeParameters changed = FullParameters();
	changed.lockLevel = TIMAdapterF1::LockLevel::Level1;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 8U);
}


// With no kernel clock the dead time cannot be converted, so a nonzero request is refused before anything is written, and the set
// stored before it stays. A zero dead time needs no clock and is accepted.
void TestZeroKernelClockRefusesNonzeroDeadTime() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, 0U);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterF1::BreakAndDeadTimeParameters previous;
	previous.breakEnable = true;
	previous.deadTimeNs = 0U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(previous) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF1::BreakAndDeadTimeParameters refused;
	refused.breakEnable = false;
	refused.deadTimeNs = 100U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(refused) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().breakEnable == true);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().deadTimeNs, 0U);

	TIMAdapterF1::BreakAndDeadTimeParameters zero;
	zero.breakEnable = true;
	zero.deadTimeNs = 0U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(zero) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 0U);
}


// After Deinitialization() the call returns noInit. A lock level outside the enum returns invalidParameter, and none of the refused
// calls stores or writes anything.
void TestRefusalsBeforeStoring() {
	ResetSimulation();
	TIMAdapterF1 timer(TIM1, kernelClockHz);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	uint32 afterReset = simTim1.BDTR;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::noInit);
	EXPECT_EQ(simTim1.BDTR, afterReset);

	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterF1::BreakAndDeadTimeParameters lock = FullParameters();
	lock.lockLevel = static_cast<TIMAdapterF1::LockLevel>(4);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(lock) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().lockLevel == TIMAdapterF1::LockLevel::Off);
}


}


int main() {
	TestDeadTimeRoundsUpAndDecodes();
	TestLargestDeadTimeAndOneNanosecondAboveIsRefused();
	TestCkdChangesDeadTimeClock();
	TestAllFieldsWrittenOnceAndRewrittenWhenUnlocked();
	TestLockLevelOneFreezesDeadTimeAndBreakFields();
	TestLockLevelsTwoAndThreeFreezeOffStateBits();
	TestLockCannotBeSetAfterAnEarlierWrite();
	TestFirstWriteSetsLockAndLockCannotBeUnlocked();
	TestPwmBeforeLockIsAnError();
	TestBreakOrLockBeforePwmWorks();
	TestLockSurvivesFromBeforeConstruction();
	TestTimerWithoutBreakIsNotSupported();
	TestTim8TakesBreakAndDeadTime();
	TestFilterAndBreak2AreNotSupported();
	TestMainOutputSetsMoeLast();
	TestDeinitializationClearsMoeBeforeResetAndKeepsLock();
	TestRefusalsBeforeStoring();
	TestZeroKernelClockRefusesNonzeroDeadTime();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTimBreakAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestTimBreakAdapterF1: all checks passed\n");
	return 0;
}
