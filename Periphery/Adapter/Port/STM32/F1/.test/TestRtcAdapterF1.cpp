#include <VHAL.h>
#include <Stm32F1RtcSim.h>
#include <Adapter/Port/STM32/F1/RTCAdapterF1.h>
#include <cstdio>


// Host tests of the F1 RTC adapter on the RTC, BKP, PWR and RCC register model. The expected counter values and weekdays come
// from GNU date (seconds from 2000-01-01 00:00:00 UTC), not from the adapter's arithmetic.


namespace {


using Rtc = RTCAdapterF1;
using DateTime = Rtc::DateTime;
using Alarm = Rtc::Alarm;
using Weekday = Rtc::Weekday;


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRtcAdapterF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// Clears the model to reset with the backup domain clocked, the RTC source selected (LSE) and synchronised.
void ResetWithClock() {
	simRtc = RTC_TypeDef{};
	simPwr = PWR_TypeDef{};
	simRcc = RCC_TypeDef{};
	simExti = EXTI_TypeDef{};
	simCounter = 0;
	simTearAtLowRead = 0;
	simDivider = 0;
	simConfigViolations = 0;
	simBackupViolations = 0;
	simRtcWrites = 0;
	simRtcConfigEntries = 0;
	simWriteOnlyReadViolations = 0;
	simBackupWrites = 0;

	for (uint32& entry : simDr) {
		entry = 0;
	}

	simApb1Enabled = LL_APB1_GRP1_PERIPH_BKP | LL_APB1_GRP1_PERIPH_PWR;
	simRcc.BDCR = RCC_BDCR_RTCSEL_LSE | RCC_BDCR_RTCEN;
	simRtc.CRL |= RTC_CRL_RSF;
}


// A 32768 Hz input: the prescaler is 32767.
Rtc MakeReadyAdapter() {
	Rtc rtc(RTC, 32768);
	Rtc::Parameters parameters;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	return rtc;
}


DateTime MakeDate(uint16 year, uint8 month, uint8 day, uint8 hours, uint8 minutes, uint8 seconds) {
	DateTime dateTime;
	dateTime.year = year;
	dateTime.month = month;
	dateTime.day = day;
	dateTime.hours = hours;
	dateTime.minutes = minutes;
	dateTime.seconds = seconds;
	return dateTime;
}


void TestNotReadyWritesNothing() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);

	simRcc.BDCR = 0;
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::notReady);
	EXPECT(simRtcWrites == 0);
	EXPECT(simBackupWrites == 0);

	simRcc.BDCR = RCC_BDCR_RTCSEL_LSE;
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::notReady);

	simRcc.BDCR = RCC_BDCR_RTCSEL_LSE | RCC_BDCR_RTCEN;
	simApb1Enabled = LL_APB1_GRP1_PERIPH_BKP;
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::notReady);
	EXPECT(simRtcWrites == 0);
	EXPECT(simBackupWrites == 0);

	// The time is not set until SetDateTime() ran, so a read reports notReady.
	simApb1Enabled = LL_APB1_GRP1_PERIPH_BKP | LL_APB1_GRP1_PERIPH_PWR;
	EXPECT(!rtc.IsTimeSet());
	EXPECT(rtc.GetDateTime().IsErr());
}


void TestInitializationSetsPrescalerInConfigurationMode() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);

	Rtc::Parameters parameters;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simRtc.PRLH.stored == 0);
	EXPECT(simRtc.PRLL.stored == 32767);
	EXPECT(simConfigViolations == 0);
	EXPECT(simBackupViolations == 0);
	EXPECT((simRtc.CRL & RTC_CRL_CNF) == 0);
	EXPECT((simPwr.CR & PWR_CR_DBP) == 0);

	// Calibration is 0 only on F1; a clock of zero or above the 20-bit prescaler is refused.
	Rtc::Parameters calibrated;
	calibrated.calibrationPpb = 1000;
	EXPECT(rtc.SetParameters(calibrated) == ResultStatus::invalidParameter);

	Rtc zeroClock(RTC, 0);
	EXPECT(zeroClock.SetParameters(parameters) == ResultStatus::invalidParameter);

	Rtc tooFast(RTC, 1048577);
	EXPECT(tooFast.SetParameters(parameters) == ResultStatus::invalidParameter);
}


// No path reads the write-only prescaler or alarm registers: the calls that touch them are all made, and none of them reads one.
void TestNoPathReadsWriteOnlyPrescalerOrAlarmRegisters() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	EXPECT(rtc.SetParameters(Rtc::Parameters{}) == ResultStatus::ok);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::ok);
	simDivider = 16383;
	EXPECT(rtc.GetDateTime().IsOk());

	Alarm alarm;
	alarm.time = MakeDate(2024, 3, 15, 10, 20, 30);
	EXPECT(rtc.SetAlarm(0, alarm) == ResultStatus::ok);
	EXPECT(rtc.DisableAlarm(0) == ResultStatus::ok);
	EXPECT(rtc.SetAlarm(0, alarm) == ResultStatus::ok);
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	EXPECT(rtc.SetParameters(Rtc::Parameters{}) == ResultStatus::ok);
	EXPECT(simWriteOnlyReadViolations == 0);
}


// The subsecond part is the divider measured against the prescaler the port wrote. With a 32000 Hz clock the prescaler is 31999, so
// a divider of 16000 is 15999 ticks into the second: 15999 * 1000000 / 32000 = 499968 microseconds.
void TestSubSecondComesFromThePrescalerWritten() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	EXPECT(rtc.SetParameters(Rtc::Parameters{}) == ResultStatus::ok);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::ok);

	Rtc other(RTC, 32000);
	EXPECT(other.SetParameters(Rtc::Parameters{}) == ResultStatus::ok);
	simDivider = 16000;
	Result<DateTime> read = other.GetDateTime();
	EXPECT(read.IsOk());
	if (read.IsOk()) {
		EXPECT(read.Value().microseconds == 499968U);
	}

	EXPECT(simWriteOnlyReadViolations == 0);
}


// A clock with another input frequency needs its prescaler written, so configuration mode is entered once for it.
void TestChangedClockFrequencyWritesPrescalerOnce() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	Rtc::Parameters parameters;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	uint32 entriesBefore = simRtcConfigEntries;

	Rtc other(RTC, 32000);
	EXPECT(other.SetParameters(parameters) == ResultStatus::ok);
	EXPECT(simRtcConfigEntries == entriesBefore + 1);
	EXPECT(simRtc.PRLL.stored == 31999);
	EXPECT(simConfigViolations == 0);
}


void TestSetDateTimeWritesCounterAndMarker() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();

	EXPECT(!rtc.IsTimeSet());
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::ok);

	// 2024-03-15 10:20:30 is 763813230 seconds after 2000-01-01 00:00:00 (GNU date).
	EXPECT(simCounter == 763813230U);
	EXPECT(simDr[1] == 0xA5A5U);
	EXPECT(rtc.IsTimeSet());

	EXPECT(simConfigViolations == 0);
	EXPECT(simBackupViolations == 0);
	EXPECT((simRtc.CRL & RTC_CRL_CNF) == 0);
	EXPECT((simPwr.CR & PWR_CR_DBP) == 0);
}


void TestGetDateTimeGivesDateWeekdayAndSubSecond() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::ok);

	// The divider counts down from 32767 and is at 16383 half a second into the second.
	simDivider = 16383;
	Result<DateTime> read = rtc.GetDateTime();
	EXPECT(read.IsOk());
	if (read.IsOk()) {
		DateTime dateTime = read.Value();
		EXPECT(dateTime.year == 2024);
		EXPECT(dateTime.month == 3);
		EXPECT(dateTime.day == 15);
		EXPECT(dateTime.hours == 10);
		EXPECT(dateTime.minutes == 20);
		EXPECT(dateTime.seconds == 30);
		EXPECT(dateTime.weekday == Weekday::Friday);
		EXPECT(dateTime.microseconds == 500000U);
	}

	// Without RSF the registers are not synchronised yet, so the read times out.
	simRtc.CRL &= ~RTC_CRL_RSF;
	EXPECT(rtc.GetDateTime().IsErr());
}


void TestCalendarBoundaries() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();

	// 2000-01-01 is the counter origin and a Saturday.
	EXPECT(rtc.SetDateTime(MakeDate(2000, 1, 1, 0, 0, 0)) == ResultStatus::ok);
	EXPECT(simCounter == 0U);
	Result<DateTime> origin = rtc.GetDateTime();
	EXPECT(origin.IsOk() && origin.Value().weekday == Weekday::Saturday);

	// 2000-01-02 12:24:32 is 131072 seconds (GNU date).
	EXPECT(rtc.SetDateTime(MakeDate(2000, 1, 2, 12, 24, 32)) == ResultStatus::ok);
	EXPECT(simCounter == 131072U);

	// 2024 is a leap year: 2024-02-29 is 762480000 seconds, a Thursday.
	EXPECT(rtc.SetDateTime(MakeDate(2024, 2, 29, 0, 0, 0)) == ResultStatus::ok);
	EXPECT(simCounter == 762480000U);
	Result<DateTime> leap = rtc.GetDateTime();
	EXPECT(leap.IsOk() && leap.Value().weekday == Weekday::Thursday);

	// The last second of the contract range: 2099-12-31 23:59:59, 3155759999 seconds, a Thursday.
	EXPECT(rtc.SetDateTime(MakeDate(2099, 12, 31, 23, 59, 59)) == ResultStatus::ok);
	EXPECT(simCounter == 3155759999U);
	Result<DateTime> last = rtc.GetDateTime();
	EXPECT(last.IsOk() && last.Value().weekday == Weekday::Thursday);

	// Outside the contract range or not a date.
	EXPECT(rtc.SetDateTime(MakeDate(1999, 12, 31, 0, 0, 0)) == ResultStatus::invalidParameter);
	EXPECT(rtc.SetDateTime(MakeDate(2100, 1, 1, 0, 0, 0)) == ResultStatus::invalidParameter);
	EXPECT(rtc.SetDateTime(MakeDate(2023, 2, 29, 0, 0, 0)) == ResultStatus::invalidParameter);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 13, 1, 0, 0, 0)) == ResultStatus::invalidParameter);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 1, 1, 24, 0, 0)) == ResultStatus::invalidParameter);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 1, 1, 0, 60, 0)) == ResultStatus::invalidParameter);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 1, 1, 0, 0, 60)) == ResultStatus::invalidParameter);
}


void TestCounterPastTheContractRangeIsOutOfRange() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();
	EXPECT(rtc.SetDateTime(MakeDate(2000, 1, 1, 0, 0, 0)) == ResultStatus::ok);

	// One second past 2099-12-31 23:59:59, and the 32-bit ceiling.
	simCounter = 3155760000U;
	EXPECT(rtc.GetDateTime().IsErr());

	simCounter = 0xFFFFFFFFU;
	EXPECT(rtc.GetDateTime().IsErr());
}


void TestReadSurvivesACarryBetweenTheCounterHalves() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();
	EXPECT(rtc.SetDateTime(MakeDate(2000, 1, 1, 0, 0, 0)) == ResultStatus::ok);

	// The counter is 0x1FFFF. The low half is read and the counter moves on to 0x20000, so the first pass sees the high
	// half 1 and the second high half 2. The read must retry and return 0x20000, which is 2000-01-02 12:24:32.
	simCounter = 0x1FFFFU;
	simTearAtLowRead = 1;
	Result<DateTime> read = rtc.GetDateTime();
	EXPECT(read.IsOk());
	if (read.IsOk()) {
		DateTime dateTime = read.Value();
		EXPECT(dateTime.year == 2000);
		EXPECT(dateTime.month == 1);
		EXPECT(dateTime.day == 2);
		EXPECT(dateTime.hours == 12);
		EXPECT(dateTime.minutes == 24);
		EXPECT(dateTime.seconds == 32);
	}
}


void TestAlarmExactMatchFiresOnce() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 0)) == ResultStatus::ok);

	int callCount = 0;
	uint8 lastIndex = 0xFF;
	rtc.onAlarm = [&callCount, &lastIndex](uint8 index) {
		callCount++;
		lastIndex = index;
	};

	Alarm alarm;
	alarm.time = MakeDate(2024, 3, 15, 10, 20, 30);
	EXPECT(rtc.GetAlarmCount() == 1);
	EXPECT(rtc.SetAlarm(0, alarm) == ResultStatus::ok);

	// 763813230 seconds, the same counter as 2024-03-15 10:20:30.
	EXPECT(((simRtc.ALRH.stored << 16) | simRtc.ALRL.stored) == 763813230U);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) != 0);

	EXPECT(rtc.SetAlarm(1, alarm) == ResultStatus::outOfRange);

	Alarm partial = alarm;
	partial.match.minutes = false;
	EXPECT(rtc.SetAlarm(0, partial) == ResultStatus::notSupported);

	Alarm byWeekday = alarm;
	byWeekday.match.byWeekday = true;
	EXPECT(rtc.SetAlarm(0, byWeekday) == ResultStatus::notSupported);

	Alarm invalid = alarm;
	invalid.time.month = 13;
	EXPECT(rtc.SetAlarm(0, invalid) == ResultStatus::invalidParameter);

	// The counter reaches the alarm: the flag is set and EXTI line 17 is pending.
	simCounter = 763813230U;
	simRtc.CRL |= RTC_CRL_ALRF;
	simExti.PR |= LL_EXTI_LINE_17;
	rtc.IrqHandler();
	EXPECT(callCount == 1);
	EXPECT(lastIndex == 0);
	EXPECT((simRtc.CRL & RTC_CRL_ALRF) == 0);
	EXPECT((simExti.PR & LL_EXTI_LINE_17) == 0);

	// A second entry with no flag set does not call the callback again.
	rtc.IrqHandler();
	EXPECT(callCount == 1);
}


void TestDisabledAlarmClearsTheFlagWithoutACallback() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 0)) == ResultStatus::ok);

	int callCount = 0;
	rtc.onAlarm = [&callCount](uint8) {
		callCount++;
	};

	Alarm alarm;
	alarm.time = MakeDate(2024, 3, 15, 10, 20, 30);
	EXPECT(rtc.SetAlarm(0, alarm) == ResultStatus::ok);
	EXPECT(rtc.DisableAlarm(1) == ResultStatus::outOfRange);
	EXPECT(rtc.DisableAlarm(0) == ResultStatus::ok);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) == 0);

	// The flag is set after a disable: it is cleared with no callback.
	simRtc.CRL |= RTC_CRL_ALRF;
	rtc.IrqHandler();
	EXPECT(callCount == 0);
	EXPECT((simRtc.CRL & RTC_CRL_ALRF) == 0);
}


void TestWakeupTimerIsNotSupported() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();

	EXPECT(rtc.SetWakeupTimer(1000) == ResultStatus::notSupported);
	EXPECT(rtc.DisableWakeupTimer() == ResultStatus::ok);
}


void TestBackupRegistersTakeTwoEntriesEach() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();
	EXPECT(rtc.SetDateTime(MakeDate(2024, 3, 15, 10, 20, 30)) == ResultStatus::ok);

	// Four user registers on medium density: register n is entries DR(2 + 2n) and DR(3 + 2n).
	EXPECT(rtc.GetBackupRegisterCount() == 4);
	EXPECT(rtc.WriteBackupRegister(0, 0x12345678U) == ResultStatus::ok);
	EXPECT(simDr[2] == 0x5678U);
	EXPECT(simDr[3] == 0x1234U);

	Result<uint32> read = rtc.ReadBackupRegister(0);
	EXPECT(read.IsOk() && read.Value() == 0x12345678U);

	EXPECT(rtc.WriteBackupRegister(3, 0xCAFEBABEU) == ResultStatus::ok);
	EXPECT(simDr[8] == 0xBABEU);
	EXPECT(simDr[9] == 0xCAFEU);

	// The time marker in DR1 is not a user register.
	EXPECT(simDr[1] == 0xA5A5U);

	EXPECT(rtc.WriteBackupRegister(4, 1U) == ResultStatus::outOfRange);
	EXPECT(rtc.ReadBackupRegister(4).IsErr());
}


void TestBackupWriteNeedsThePwrClock() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();

	simApb1Enabled = LL_APB1_GRP1_PERIPH_BKP;
	EXPECT(rtc.WriteBackupRegister(0, 7U) == ResultStatus::notReady);
	EXPECT(simBackupWrites == 0);
	EXPECT(simDr[2] == 0U);
}


void TestBackupAccessIsRestored() {
	ResetWithClock();
	Rtc rtc = MakeReadyAdapter();

	// DBP is off before a write, so it is off after.
	EXPECT(rtc.WriteBackupRegister(1, 5U) == ResultStatus::ok);
	EXPECT((simPwr.CR & PWR_CR_DBP) == 0);
	EXPECT(simBackupViolations == 0);

	// DBP is already on, so the write leaves it on.
	simPwr.CR |= PWR_CR_DBP;
	EXPECT(rtc.WriteBackupRegister(1, 6U) == ResultStatus::ok);
	EXPECT((simPwr.CR & PWR_CR_DBP) != 0);
}


}


int main() {
	TestNotReadyWritesNothing();
	TestInitializationSetsPrescalerInConfigurationMode();
	TestSetDateTimeWritesCounterAndMarker();
	TestGetDateTimeGivesDateWeekdayAndSubSecond();
	TestCalendarBoundaries();
	TestCounterPastTheContractRangeIsOutOfRange();
	TestReadSurvivesACarryBetweenTheCounterHalves();
	TestAlarmExactMatchFiresOnce();
	TestDisabledAlarmClearsTheFlagWithoutACallback();
	TestWakeupTimerIsNotSupported();
	TestBackupRegistersTakeTwoEntriesEach();
	TestBackupWriteNeedsThePwrClock();
	TestBackupAccessIsRestored();
	TestChangedClockFrequencyWritesPrescalerOnce();
	TestNoPathReadsWriteOnlyPrescalerOrAlarmRegisters();
	TestSubSecondComesFromThePrescalerWritten();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRtcAdapterF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRtcAdapterF1: all checks passed\n");
	return 0;
}
