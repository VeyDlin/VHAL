#include <VHAL.h>
#include <Stm32G0RtcSim.h>
#include <Adapter/Port/STM32/G0/RTCAdapterG0.h>
#include <array>
#include <cstdio>


// Host tests of the G0 RTC adapter's SetParameters() and Deinitialization(). The register model of the RTC, of the TAMP backup
// registers and of the clock checks is in shim/Stm32G0RtcSim.h. The checks are: the alarms, the wakeup timer and their interrupts are
// off, and the calendar, the prescalers, the calibration and the backup registers keep their values; LL_RTC_DeInit is never called; the
// before-hook runs first, then a stopped clock refuses with notReady and changes nothing; a failing before-hook changes nothing; the hooks run around the call; the
// operations return noInit until SetParameters(), which keeps the calendar; the destructor turns off only an initialized adapter; a
// repeated SetParameters() with the same values, or with only a new calibration, does not enter init mode (the calendar keeps running
// and its subsecond phase is kept); and a clock that needs other prescalers enters init mode once.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRtcAdapterG0.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRtcAdapterG0.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


// The bits of CR that enable an alarm, the wakeup timer, or one of their interrupts.
const uint32 AlarmAndWakeupEnableMask = RTC_CR_ALRAE | RTC_CR_ALRBE | RTC_CR_WUTE | RTC_CR_ALRAIE | RTC_CR_ALRBIE | RTC_CR_WUTIE;


// The calendar and the backup registers of the model, captured before a call and compared after it.
struct RtcSnapshot {
	uint32 TR = 0;
	uint32 DR = 0;
	uint32 SSR = 0;
	uint32 PRER = 0;
	uint32 CALR = 0;
	std::array<uint32, 5> backup = { 0, 0, 0, 0, 0 };
};


void ResetCase() {
	simRtc = RTC_TypeDef();
	simTamp = TAMP_TypeDef();
	simApb1Clock = LL_APB1_GRP1_PERIPH_PWR | LL_APB1_GRP1_PERIPH_RTC;
	simRtcClock = true;
	simBackupAccess = false;
	simRtcDeInitCalls = 0;
	simRtcInitModeEntries = 0;
	simExtiRisingPending = 0;
}


RtcSnapshot Capture() {
	RtcSnapshot snapshot;
	snapshot.TR = simRtc.TR;
	snapshot.DR = simRtc.DR;
	snapshot.SSR = simRtc.SSR;
	snapshot.PRER = simRtc.PRER;
	snapshot.CALR = simRtc.CALR;
	snapshot.backup = { simTamp.BKP0R, simTamp.BKP1R, simTamp.BKP2R, simTamp.BKP3R, simTamp.BKP4R };
	return snapshot;
}


void ExpectSameCalendarAndBackup(const RtcSnapshot &before) {
	EXPECT_EQ(simRtc.TR, before.TR);
	EXPECT_EQ(simRtc.DR, before.DR);
	EXPECT_EQ(simRtc.SSR, before.SSR);
	EXPECT_EQ(simRtc.PRER, before.PRER);
	EXPECT_EQ(simRtc.CALR, before.CALR);
	EXPECT_EQ(simTamp.BKP0R, before.backup[0]);
	EXPECT_EQ(simTamp.BKP1R, before.backup[1]);
	EXPECT_EQ(simTamp.BKP2R, before.backup[2]);
	EXPECT_EQ(simTamp.BKP3R, before.backup[3]);
	EXPECT_EQ(simTamp.BKP4R, before.backup[4]);
}


// A probe reads the state that the port keeps.
class RtcProbe : public RTCAdapterG0 {
public:
	RtcProbe(RTC_TypeDef *rtc, uint32 clockHz): RTCAdapterG0(rtc, clockHz) { }

	PeripheryState State() const {
		return peripheryState;
	}
};


// The calendar date and time that the tests set and check.
RTCAdapterG0::DateTime SampleDateTime() {
	RTCAdapterG0::DateTime dateTime;
	dateTime.year = 2026;
	dateTime.month = 12;
	dateTime.day = 6;
	dateTime.hours = 10;
	dateTime.minutes = 20;
	dateTime.seconds = 30;
	return dateTime;
}


// A running RTC on the LSE frequency, with a calendar, two alarms, the wakeup timer and a backup register in use.
void StartRtc(RtcProbe &rtc) {
	RTCAdapterG0::Parameters parameters;
	rtc.SetParameters(parameters);
	rtc.SetDateTime(SampleDateTime());

	RTCAdapterG0::Alarm alarm;
	alarm.time.hours = 7;
	alarm.time.minutes = 0;
	alarm.time.seconds = 0;
	rtc.SetAlarm(0, alarm);
	rtc.SetAlarm(1, alarm);
	rtc.SetWakeupTimer(1000);
	rtc.WriteBackupRegister(2, 0xCAFEU);
}


// Deinitialization() stops both alarms, the wakeup timer and their interrupts, and nothing else. The calendar, the prescalers, the
// calibration and the backup registers keep their values, and LL_RTC_DeInit is never called.
void TestDeinitializationStopsAlarmsAndWakeupOnly() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	StartRtc(rtc);
	EXPECT((simRtc.CR & AlarmAndWakeupEnableMask) == AlarmAndWakeupEnableMask);
	RtcSnapshot before = Capture();
	uint32 apb1Before = simApb1Clock;

	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(simRtc.CR & AlarmAndWakeupEnableMask, 0);
	ExpectSameCalendarAndBackup(before);
	EXPECT_EQ(simRtcDeInitCalls, 0);
	EXPECT_EQ(simApb1Clock, apb1Before);
	EXPECT(rtc.State() == IAdapter::PeripheryState::deinitialized);
}


// The before-hook runs first, as it does on every other RTC port. A stopped clock then refuses the call with notReady, and nothing changes.
void TestStoppedClockRunsBeforeHookThenRefusesWithNothingChanged() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	StartRtc(rtc);
	uint32 crBefore = simRtc.CR;
	RtcSnapshot before = Capture();
	int beforeHookCalls = 0;
	rtc.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		beforeHookCalls++;
		return ResultStatus::ok;
	};
	simRtcClock = false;

	EXPECT(rtc.Deinitialization() == ResultStatus::notReady);
	EXPECT_EQ(beforeHookCalls, 1);
	EXPECT_EQ(simRtc.CR, crBefore);
	ExpectSameCalendarAndBackup(before);
	EXPECT(rtc.State() == IAdapter::PeripheryState::initialized);
}


// A failing before-hook stops the call: the alarms keep running, and the state stays initialized.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	StartRtc(rtc);
	uint32 crBefore = simRtc.CR;
	rtc.beforePeripheryDeinitialization = []() -> ResultStatus {
		return ResultStatus::busy;
	};

	EXPECT(rtc.Deinitialization() == ResultStatus::busy);
	EXPECT_EQ(simRtc.CR, crBefore);
	EXPECT(rtc.State() == IAdapter::PeripheryState::initialized);
}


// The before-hook sees the alarms running, and the after-hook sees them off and the state deinitialized.
void TestHooksRunAroundTheCall() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	StartRtc(rtc);
	bool alarmSeenByBeforeHook = false;
	// The after hook writes two flags into one struct, and its lambda captures that struct and the adapter: two pointers, which a Callback::Function holds.
	struct AfterHookFlags {
		bool alarm = true;
		bool deinitialized = false;
	};
	AfterHookFlags afterFlags;
	bool& alarmSeenByAfterHook = afterFlags.alarm;
	bool& deinitializedSeenByAfterHook = afterFlags.deinitialized;
	rtc.beforePeripheryDeinitialization = [&]() -> ResultStatus {
		alarmSeenByBeforeHook = (simRtc.CR & RTC_CR_ALRAE) != 0;
		return ResultStatus::ok;
	};
	rtc.afterPeripheryDeinitialization = [&afterFlags, &rtc]() -> ResultStatus {
		afterFlags.alarm = (simRtc.CR & RTC_CR_ALRAE) != 0;
		afterFlags.deinitialized = rtc.State() == IAdapter::PeripheryState::deinitialized;
		return ResultStatus::ok;
	};

	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	EXPECT(alarmSeenByBeforeHook);
	EXPECT(!alarmSeenByAfterHook);
	EXPECT(deinitializedSeenByAfterHook);
}


// After the call every operation that returns a status returns noInit and changes nothing. SetParameters() then brings the adapter back,
// the calendar is still the one that was set, and the backup register still holds its value.
void TestOperationsReturnNoInitAndKeepTheCalendarUntilSetParameters() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	StartRtc(rtc);
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	RtcSnapshot before = Capture();
	uint32 crBefore = simRtc.CR;

	RTCAdapterG0::Alarm alarm;
	EXPECT(rtc.SetDateTime(SampleDateTime()) == ResultStatus::noInit);
	EXPECT(rtc.GetDateTime().IsErr());
	EXPECT(rtc.GetDateTime().Error() == ResultStatus::noInit);
	EXPECT(rtc.SetAlarm(0, alarm) == ResultStatus::noInit);
	EXPECT(rtc.DisableAlarm(0) == ResultStatus::noInit);
	EXPECT(rtc.SetWakeupTimer(1000) == ResultStatus::noInit);
	EXPECT(rtc.DisableWakeupTimer() == ResultStatus::noInit);
	EXPECT(rtc.WriteBackupRegister(1, 0x1234U) == ResultStatus::noInit);
	EXPECT(rtc.ReadBackupRegister(2).IsErr());
	EXPECT(rtc.ReadBackupRegister(2).Error() == ResultStatus::noInit);
	EXPECT_EQ(simRtc.CR, crBefore);
	ExpectSameCalendarAndBackup(before);

	RTCAdapterG0::Parameters parameters;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(rtc.State() == IAdapter::PeripheryState::initialized);
	EXPECT(rtc.IsTimeSet());

	Result<RTCAdapterG0::DateTime> dateTime = rtc.GetDateTime();
	EXPECT(dateTime.IsOk());
	EXPECT_EQ(dateTime.Value().year, 2026);
	EXPECT_EQ(dateTime.Value().month, 12);
	EXPECT_EQ(dateTime.Value().day, 6);
	EXPECT_EQ(dateTime.Value().hours, 10);
	EXPECT_EQ(dateTime.Value().minutes, 20);
	EXPECT_EQ(dateTime.Value().seconds, 30);

	Result<uint32> backup = rtc.ReadBackupRegister(2);
	EXPECT(backup.IsOk());
	EXPECT_EQ(backup.Value(), 0xCAFEU);
}


// SetParameters() with the values the port already holds writes nothing that needs init mode, so the calendar is not paused and its
// subsecond phase is kept.
void TestSetParametersWithSameValuesKeepsCalendarRunning() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	RTCAdapterG0::Parameters parameters;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(rtc.SetDateTime(SampleDateTime()) == ResultStatus::ok);
	simRtc.SSR = 100;
	RtcSnapshot before = Capture();
	uint32 entriesBefore = simRtcInitModeEntries;

	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simRtcInitModeEntries, entriesBefore);
	ExpectSameCalendarAndBackup(before);
	EXPECT(rtc.State() == IAdapter::PeripheryState::initialized);
	EXPECT(rtc.IsTimeSet());
}


// The calibration is written outside init mode (CALR takes effect on the fly), so a new calibration alone does not pause the calendar.
void TestCalibrationChangeKeepsCalendarRunning() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	RTCAdapterG0::Parameters parameters;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(rtc.SetDateTime(SampleDateTime()) == ResultStatus::ok);
	simRtc.SSR = 100;
	uint32 tr = simRtc.TR;
	uint32 dr = simRtc.DR;
	uint32 prer = simRtc.PRER;
	uint32 entriesBefore = simRtcInitModeEntries;

	// -100000 ppb slows the clock by 100 ppm: 105 CALM counts over the 32 s window, no CALP pulse.
	parameters.calibrationPpb = -100000;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simRtcInitModeEntries, entriesBefore);
	EXPECT_EQ(simRtc.CALR & RTC_CALR_CALM_Msk, 105);
	EXPECT_EQ(simRtc.CALR & RTC_CALR_CALP, 0);
	EXPECT_EQ(simRtc.TR, tr);
	EXPECT_EQ(simRtc.DR, dr);
	EXPECT_EQ(simRtc.SSR, 100);
	EXPECT_EQ(simRtc.PRER, prer);
}


// A clock whose prescalers differ from the ones in place needs them written, so init mode is entered once, and the prescalers are
// those of the new clock.
void TestChangedClockFrequencyEntersInitModeOnce() {
	ResetCase();
	RtcProbe rtc(RTC, 32768);
	RTCAdapterG0::Parameters parameters;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	uint32 entriesBefore = simRtcInitModeEntries;

	// 32000 Hz is divided by 128 and 250, so the synchronous prescaler is 249 where the 32768 Hz clock has 255.
	RtcProbe other(RTC, 32000);
	EXPECT(other.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simRtcInitModeEntries, entriesBefore + 1);
	EXPECT_EQ(LL_RTC_GetAsynchPrescaler(RTC), 127);
	EXPECT_EQ(LL_RTC_GetSynchPrescaler(RTC), 249);
}


// A never-initialized adapter's destructor does nothing. An initialized one's destructor stops its alarms and the wakeup timer, and
// leaves the calendar and the backup registers as they were.
void TestDestructorTurnsOffOnlyAnInitializedRtc() {
	ResetCase();
	{
		RtcProbe never(RTC, 32768);
		EXPECT(never.State() == IAdapter::PeripheryState::notInitialized);
	}
	EXPECT_EQ(simRtc.CR, 0);
	EXPECT_EQ(simRtcDeInitCalls, 0);

	RtcSnapshot before;
	{
		RtcProbe rtc(RTC, 32768);
		StartRtc(rtc);
		before = Capture();
	}
	EXPECT_EQ(simRtc.CR & AlarmAndWakeupEnableMask, 0);
	ExpectSameCalendarAndBackup(before);
	EXPECT_EQ(simRtcDeInitCalls, 0);
}


} // namespace


int main() {
	TestDeinitializationStopsAlarmsAndWakeupOnly();
	TestStoppedClockRunsBeforeHookThenRefusesWithNothingChanged();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunAroundTheCall();
	TestOperationsReturnNoInitAndKeepTheCalendarUntilSetParameters();
	TestDestructorTurnsOffOnlyAnInitializedRtc();
	TestSetParametersWithSameValuesKeepsCalendarRunning();
	TestCalibrationChangeKeepsCalendarRunning();
	TestChangedClockFrequencyEntersInitModeOnce();

	if (failureCount != 0) {
		std::fprintf(stderr, "%d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("all G0 RTC checks passed\n");
	return 0;
}
