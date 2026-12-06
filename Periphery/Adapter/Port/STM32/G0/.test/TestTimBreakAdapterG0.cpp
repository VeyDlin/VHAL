#include <Protocols/USB/.test/shim/VHAL.h>
#include <Stm32G0TimSim.h>
#include <Adapter/Port/STM32/G0/TIMAdapterG0.h>
#include <cstdio>


// Host tests of the G0 break and dead-time configuration of TIMAdapterG0.h. The dead-time generator follows RM0444 section 21.4.20
// (TIM1_BDTR, DTG[7:0]), and the dead-time clock tDTS is the timer kernel clock divided by CKD, from section 21.4.1 (CKD[1:0]). The
// lock rules follow LOCK[1:0] in section 21.4.20 and the break function of section 21.3.16. MOE is bit 15 of the same register. TIM15
// has a break and its filter but no break 2, as section 25.5.16 shows, and TIM2 and TIM14 have no BDTR.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestTimBreakAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestTimBreakAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// At 8 MHz the dead-time clock is 125 ns with CKD = 1, so every step of the encoding is a whole number of nanoseconds.
constexpr uint32 kernelClockHz = 8000000U;


// The adapter's dead-time and break state is read through the public getters and the simulated register only.
class TimBreakProbe: public TIMAdapterG0 {
public:
	TimBreakProbe(TIM_TypeDef *timer): TIMAdapterG0(timer, kernelClockHz) { }
};


// Clears the registers, the reset record and the BDTR write record. The write record is what an MCU reset clears, so it is cleared here
// and only here.
void ResetSimulation() {
	simTim1 = TIM_TypeDef{};
	simTim2 = TIM_TypeDef{};
	simTim14 = TIM_TypeDef{};
	simTim15 = TIM_TypeDef{};
	simDeInitCalls.clear();
	simDeInitBdtrAtReset = 0U;
	simTimBdtrWrittenInstances.clear();
}


TIMAdapterG0::Parameters ConfiguredParameters() {
	TIMAdapterG0::Parameters value;
	value.period = 1000;
	return value;
}


// Every field of the struct is set away from its default, on a timer with a break 2. The dead time of 1000 ns is 8 ticks at 125 ns.
TIMAdapterG0::BreakAndDeadTimeParameters FullParameters() {
	TIMAdapterG0::BreakAndDeadTimeParameters value;
	value.deadTimeNs = 1000;
	value.breakEnable = true;
	value.breakPolarity = TIMAdapterG0::BreakPolarity::High;
	value.breakFilter = 5;
	value.break2Enable = true;
	value.break2Polarity = TIMAdapterG0::BreakPolarity::High;
	value.break2Filter = 9;
	value.lockLevel = TIMAdapterG0::LockLevel::Off;
	value.automaticOutput = true;
	value.offStateIdle = true;
	value.offStateRun = true;
	return value;
}


// The BDTR word that FullParameters() writes with LOCK off: DTG = 8 at bits 7:0, BKE at 12, BKP at 13, BKF at 19:16, AOE at 14,
// BK2E at 24, BK2P at 25, BK2F at 23:20, OSSI at 10 and OSSR at 11. MOE is not set by the configuration call.
constexpr uint32 fullWordWithoutLock = TIM_BDTR_BKE | TIM_BDTR_BKP | (5U << TIM_BDTR_BKF_Pos) | TIM_BDTR_BK2E | TIM_BDTR_BK2P |
	(9U << TIM_BDTR_BK2F_Pos) | TIM_BDTR_AOE | TIM_BDTR_OSSI | TIM_BDTR_OSSR | 8U;


// Each row is a requested dead time, the DTG value the manual gives for the rounded-up tick count, and the dead time that value
// decodes to. The rows are the four ranges of DTG[7:5] at their boundaries, and the first step above each range, at tDTS = 125 ns:
// 0xx gives DT = DTG x tDTS up to DTG 127; 10x gives DT = (64 + DTG[5:0]) x 2 x tDTS from DTG 128; 110 gives (32 + DTG[4:0]) x 8 x tDTS
// from DTG 192; 111 gives (32 + DTG[4:0]) x 16 x tDTS from DTG 224, and its largest value is DTG 255 at 1008 ticks.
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
		TIMAdapterG0::BreakAndDeadTimeParameters value;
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

	TIMAdapterG0::BreakAndDeadTimeParameters largest;
	largest.deadTimeNs = 126000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(largest) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;
	EXPECT_EQ(before & TIM_BDTR_DTG, 255U);

	TIMAdapterG0::BreakAndDeadTimeParameters above;
	above.deadTimeNs = 126001U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(above) == ResultStatus::outOfRange);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetDeadTimeNs(), 126000U);
}


// The dead-time clock is the kernel clock divided by CKD. 1000 ns is 8 ticks at CKD 1, 4 ticks at CKD 2 and 2 ticks at CKD 4, and a
// request that is not a multiple of tDTS rounds up to it: 125 ns at CKD 4 is one tick of 500 ns.
void TestCkdChangesDeadTimeClock() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters value;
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

	TIMAdapterG0::BreakAndDeadTimeParameters small;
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

	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, fullWordWithoutLock);

	TIMAdapterG0::BreakAndDeadTimeParameters second;
	second.breakEnable = true;
	second.breakFilter = 3;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(second) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, TIM_BDTR_BKE | (3U << TIM_BDTR_BKF_Pos));
}


// LOCK level 1 freezes DTG, BKE, BKP, AOE, BKF, BK2E, BK2P and BK2F. A refused call leaves BDTR as it was. OSSI and OSSR are not
// frozen at this level, so they can still change.
void TestLockLevelOneFreezesDeadTimeAndBreakFields() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterG0::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterG0::BreakAndDeadTimeParameters changed = locked;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.breakEnable = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.breakPolarity = TIMAdapterG0::BreakPolarity::Low;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.breakFilter = 4;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.automaticOutput = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	changed = locked;
	changed.break2Filter = 1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);
}


// Without break 2, OSSI and OSSR are not frozen at level 1, so they can change. BRKIN2 needs both set, so break 2 is off here.
void TestLockLevelOneLeavesOffStateBitsFreeWithoutBreak2() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterG0::LockLevel::Level1;
	locked.break2Enable = false;
	locked.break2Filter = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterG0::BreakAndDeadTimeParameters changed = locked;
	changed.offStateIdle = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, before & ~TIM_BDTR_OSSI);

	changed.offStateRun = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, before & ~(TIM_BDTR_OSSI | TIM_BDTR_OSSR));
}


// LOCK level 2 adds OSSI and OSSR. LOCK level 3 adds nothing more to BDTR, so it also freezes both.
void TestLockLevelsTwoAndThreeFreezeOffStateBits() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterG0::LockLevel::Level2;
	locked.break2Enable = false;
	locked.break2Filter = 0;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterG0::BreakAndDeadTimeParameters changed = locked;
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
	locked.lockLevel = TIMAdapterG0::LockLevel::Level3;
	EXPECT(level3.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	before = simTim1.BDTR;

	changed = locked;
	changed.offStateRun = false;
	EXPECT(level3.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);
}


// The lock level is written once, with the first BDTR write after reset. Once BDTR has been written with no lock, a lock cannot be
// set until the next reset, and a locked register cannot be unlocked.
void TestLockCannotChangeAfterFirstWrite() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterG0::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterG0::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, before);

	ResetSimulation();
	TimBreakProbe locking(TIM1);
	EXPECT(locking.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	locked = FullParameters();
	locked.lockLevel = TIMAdapterG0::LockLevel::Level1;
	EXPECT(locking.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);
	TIMAdapterG0::BreakAndDeadTimeParameters unlock = FullParameters();
	EXPECT(locking.ConfigBreakAndDeadTimeParameters(unlock) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 1U << TIM_BDTR_LOCK_Pos);
}


// The output compare call writes MOE to BDTR, and that write freezes LOCK at 0. A break set with a lock after it returns error, and the
// register keeps LOCK at 0. The wrapper keeps the set it had before, which is none.
void TestLockAfterPwmOutputIsRefused() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::OutputCompareParameters outputCompare;
	outputCompare.channel = TIMAdapterG0::Channel::C1;
	outputCompare.compare = 1234;
	EXPECT(timer.ConfigOutputCompareParameters({ outputCompare }) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	TIMAdapterG0::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterG0::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 0U);
	EXPECT(timer.GetBreakAndDeadTimeParameters().lockLevel == TIMAdapterG0::LockLevel::Off);
}


// A lock that survived Deinitialization() is modelled as a register that already holds LOCK level 1 when the adapter is constructed.
// A change to a frozen field returns error and writes nothing.
void TestFrozenFieldOfALockedRegisterIsRefused() {
	ResetSimulation();
	uint32 lockedWord = fullWordWithoutLock | (1U << TIM_BDTR_LOCK_Pos);
	simTim1.BDTR = lockedWord;
	simTimBdtrWrittenInstances.push_back(&simTim1);

	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters lockedValue = FullParameters();
	lockedValue.lockLevel = TIMAdapterG0::LockLevel::Level1;

	TIMAdapterG0::BreakAndDeadTimeParameters changed = lockedValue;
	changed.deadTimeNs = 2000U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(changed) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR, lockedWord);
}


// A break with a lock, set before the output compare call, is kept by that call: MOE is set, and LOCK and the break fields stay.
void TestBreakWithLockBeforePwmOutputWorks() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters locked = FullParameters();
	locked.lockLevel = TIMAdapterG0::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(locked) == ResultStatus::ok);

	TIMAdapterG0::OutputCompareParameters outputCompare;
	outputCompare.channel = TIMAdapterG0::Channel::C1;
	outputCompare.compare = 1234;
	EXPECT(timer.ConfigOutputCompareParameters({ outputCompare }) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR, fullWordWithoutLock | (1U << TIM_BDTR_LOCK_Pos) | TIM_BDTR_MOE);
}


// BRKIN2 must only be used with OSSR = OSSI = 1 (RM0444 section 21.4.20, the note of bit 24 BK2E). A break 2 with either bit clear
// returns invalidParameter, and nothing is written or stored. With break 2 off, the two bits are not required.
void TestBreak2NeedsOffStateIdleAndRun() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterG0::BreakAndDeadTimeParameters runOff = FullParameters();
	runOff.deadTimeNs = 2000U;
	runOff.offStateRun = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(runOff) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);

	TIMAdapterG0::BreakAndDeadTimeParameters idleOff = FullParameters();
	idleOff.deadTimeNs = 2000U;
	idleOff.offStateIdle = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(idleOff) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);

	TIMAdapterG0::BreakAndDeadTimeParameters bothOff = idleOff;
	bothOff.offStateRun = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(bothOff) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().deadTimeNs, 1000U);

	TIMAdapterG0::BreakAndDeadTimeParameters noBreak2 = FullParameters();
	noBreak2.break2Enable = false;
	noBreak2.break2Filter = 0;
	noBreak2.offStateIdle = false;
	noBreak2.offStateRun = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(noBreak2) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_BK2E, 0U);
}


// TIM2 and TIM14 have no break input and no BDTR, so the call returns notSupported and writes nothing.
void TestTimerWithoutBreakIsNotSupported() {
	ResetSimulation();
	TimBreakProbe timer(TIM2);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	simTim2.BDTR = 0U;

	TIMAdapterG0::BreakAndDeadTimeParameters value;
	value.breakEnable = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::notSupported);
	EXPECT_EQ(simTim2.BDTR, 0U);

	TIMAdapterG0::BreakAndDeadTimeParameters filtered;
	filtered.breakFilter = 3;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(filtered) == ResultStatus::notSupported);
	EXPECT_EQ(simTim2.BDTR, 0U);

	TimBreakProbe timer14(TIM14);
	EXPECT(timer14.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer14.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::notSupported);
	EXPECT_EQ(simTim14.BDTR, 0U);
}


// TIM15 has a break and its filter, but no break 2 (RM0444 section 25.5.16, bits 25:20 reserved). A break 2 request, or a break 2
// filter, returns notSupported and writes nothing.
void TestTimerWithoutBreak2RefusesBreak2() {
	ResetSimulation();
	TimBreakProbe timer(TIM15);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters value;
	value.deadTimeNs = 1000U;
	value.breakEnable = true;
	value.breakFilter = 3;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(value) == ResultStatus::ok);
	EXPECT_EQ(simTim15.BDTR, TIM_BDTR_BKE | (3U << TIM_BDTR_BKF_Pos) | 8U);
	uint32 before = simTim15.BDTR;

	TIMAdapterG0::BreakAndDeadTimeParameters withBreak2 = value;
	withBreak2.break2Enable = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(withBreak2) == ResultStatus::notSupported);
	EXPECT_EQ(simTim15.BDTR, before);

	TIMAdapterG0::BreakAndDeadTimeParameters withBreak2Filter = value;
	withBreak2Filter.break2Filter = 1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(withBreak2Filter) == ResultStatus::notSupported);
	EXPECT_EQ(simTim15.BDTR, before);
}


// The main output is set last, by the call itself, and a call without it keeps MOE that was already set. A refused call sets nothing.
void TestMainOutputSetsMoeLast() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters on;
	on.breakEnable = true;
	on.mainOutput = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(on) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	TIMAdapterG0::BreakAndDeadTimeParameters off;
	off.breakEnable = false;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(off) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	ResetSimulation();
	TimBreakProbe locked(TIM1);
	EXPECT(locked.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	TIMAdapterG0::BreakAndDeadTimeParameters lockedValue = FullParameters();
	lockedValue.lockLevel = TIMAdapterG0::LockLevel::Level1;
	lockedValue.mainOutput = false;
	EXPECT(locked.ConfigBreakAndDeadTimeParameters(lockedValue) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);

	TIMAdapterG0::BreakAndDeadTimeParameters refused = lockedValue;
	refused.deadTimeNs = 2000U;
	refused.mainOutput = true;
	EXPECT(locked.ConfigBreakAndDeadTimeParameters(refused) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_MOE, 0U);
}


// The port clears MOE before the reset, so the outputs leave their on state. The reset clears the register, but the LOCK bits are
// written only once after an MCU reset, so a lock asked for after the reset is refused with error.
void TestDeinitializationClearsMoeBeforeReset() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters on = FullParameters();
	on.mainOutput = true;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(on) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) != 0U);

	simDeInitCalls.clear();
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simDeInitCalls.size(), 1U);
	EXPECT(simDeInitCalls.size() == 1U && simDeInitCalls[0] == &simTim1);
	EXPECT_EQ(simDeInitBdtrAtReset & TIM_BDTR_MOE, 0U);
	EXPECT_EQ(simTim1.BDTR, 0U);

	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	TIMAdapterG0::BreakAndDeadTimeParameters relocked = FullParameters();
	relocked.lockLevel = TIMAdapterG0::LockLevel::Level1;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(relocked) == ResultStatus::error);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_LOCK, 0U);
}


// With no kernel clock the dead time cannot be converted, so a nonzero request is refused before anything is written, and the set
// stored before it stays. A zero dead time needs no clock and is accepted.
void TestZeroKernelClockRefusesNonzeroDeadTime() {
	ResetSimulation();
	TIMAdapterG0 timer(TIM1, 0U);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);

	TIMAdapterG0::BreakAndDeadTimeParameters previous;
	previous.breakEnable = true;
	previous.deadTimeNs = 0U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(previous) == ResultStatus::ok);
	uint32 before = simTim1.BDTR;

	TIMAdapterG0::BreakAndDeadTimeParameters refused;
	refused.breakEnable = false;
	refused.deadTimeNs = 100U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(refused) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().breakEnable == true);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().deadTimeNs, 0U);

	TIMAdapterG0::BreakAndDeadTimeParameters zero;
	zero.breakEnable = true;
	zero.deadTimeNs = 0U;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(zero) == ResultStatus::ok);
	EXPECT_EQ(simTim1.BDTR & TIM_BDTR_DTG, 0U);
}


// With MOE clear, Deinitialization() makes no BDTR write, so the LOCK bits are not frozen by the call. The write is observed through
// the shim's record of BDTR writes, which is cleared just before the call.
void TestDeinitializationWithMoeClearDoesNotWriteBdtr() {
	ResetSimulation();
	TimBreakProbe timer(TIM1);
	EXPECT(timer.SetParameters(ConfiguredParameters()) == ResultStatus::ok);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(FullParameters()) == ResultStatus::ok);
	EXPECT((simTim1.BDTR & TIM_BDTR_MOE) == 0U);

	simTimBdtrWrittenInstances.clear();
	EXPECT(timer.Deinitialization() == ResultStatus::ok);
	EXPECT(simTimBdtrWrittenInstances.empty());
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

	TIMAdapterG0::BreakAndDeadTimeParameters filter = FullParameters();
	filter.breakFilter = 16;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(filter) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().breakFilter, 5U);

	TIMAdapterG0::BreakAndDeadTimeParameters break2Filter = FullParameters();
	break2Filter.break2Filter = 16;
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(break2Filter) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT_EQ(timer.GetBreakAndDeadTimeParameters().break2Filter, 9U);

	TIMAdapterG0::BreakAndDeadTimeParameters lock = FullParameters();
	lock.lockLevel = static_cast<TIMAdapterG0::LockLevel>(4);
	EXPECT(timer.ConfigBreakAndDeadTimeParameters(lock) == ResultStatus::invalidParameter);
	EXPECT_EQ(simTim1.BDTR, before);
	EXPECT(timer.GetBreakAndDeadTimeParameters().lockLevel == TIMAdapterG0::LockLevel::Off);
}


}


int main() {
	TestDeadTimeRoundsUpAndDecodes();
	TestLargestDeadTimeAndOneNanosecondAboveIsRefused();
	TestCkdChangesDeadTimeClock();
	TestAllFieldsWrittenOnceAndRewrittenWhenUnlocked();
	TestLockLevelOneFreezesDeadTimeAndBreakFields();
	TestLockLevelsTwoAndThreeFreezeOffStateBits();
	TestLockCannotChangeAfterFirstWrite();
	TestLockLevelOneLeavesOffStateBitsFreeWithoutBreak2();
	TestLockAfterPwmOutputIsRefused();
	TestFrozenFieldOfALockedRegisterIsRefused();
	TestBreakWithLockBeforePwmOutputWorks();
	TestBreak2NeedsOffStateIdleAndRun();
	TestTimerWithoutBreakIsNotSupported();
	TestTimerWithoutBreak2RefusesBreak2();
	TestMainOutputSetsMoeLast();
	TestDeinitializationClearsMoeBeforeReset();
	TestRefusalsBeforeStoring();
	TestZeroKernelClockRefusesNonzeroDeadTime();
	TestDeinitializationWithMoeClearDoesNotWriteBdtr();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestTimBreakAdapterG0: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestTimBreakAdapterG0: all checks passed\n");
	return 0;
}
