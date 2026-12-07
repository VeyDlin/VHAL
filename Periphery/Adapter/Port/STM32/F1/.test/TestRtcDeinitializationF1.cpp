#include <VHAL.h>
#include <Stm32F1RtcSim.h>
#include <Adapter/Port/STM32/F1/RTCAdapterF1.h>
#include <cstdio>


// Host tests of the F1 RTC Deinitialization(). It disables the alarm and its interrupt only. The counter, the prescaler, the
// alarm value, the time marker and the backup registers keep their values, and the RTC_CRH bits and the clock source are not
// reset. LL_RTC_DeInit is not called, because it clears the counter and the prescaler and writes the backup domain.


namespace {


using Rtc = RTCAdapterF1;
using DateTime = Rtc::DateTime;
using Alarm = Rtc::Alarm;


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRtcDeinitializationF1.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRtcDeinitializationF1.cpp:%d: check failed: %s (actual %llu, expected %llu)\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual " == " #expected, __LINE__)


// The backup domain clocked, the LSE selected and enabled, and the RTC synchronised.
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
	simBackupWrites = 0;

	for (uint32& entry : simDr) {
		entry = 0;
	}

	simApb1Enabled = LL_APB1_GRP1_PERIPH_BKP | LL_APB1_GRP1_PERIPH_PWR;
	simRcc.BDCR = RCC_BDCR_RTCSEL_LSE | RCC_BDCR_RTCEN;
	simRtc.CRL |= RTC_CRL_RSF;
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


Alarm MakeAlarm(const DateTime& time) {
	Alarm alarm;
	alarm.time = time;
	alarm.match.seconds = true;
	alarm.match.minutes = true;
	alarm.match.hours = true;
	alarm.match.day = true;
	return alarm;
}


// Arms the alarm, writes a time and a backup register, and then sets the alarm flag as a fired alarm would.
void ArmAdapter(Rtc& rtc) {
	EXPECT(rtc.SetParameters(Rtc::Parameters{}) == ResultStatus::ok);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 5, 17, 10, 20, 30)) == ResultStatus::ok);
	EXPECT(rtc.SetAlarm(0, MakeAlarm(MakeDate(2024, 5, 17, 10, 21, 0))) == ResultStatus::ok);
	EXPECT(rtc.WriteBackupRegister(0, 0x12345678U) == ResultStatus::ok);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) != 0);

	simRtc.CRL |= RTC_CRL_ALRF;
}


// The call disables the alarm and its flag and leaves every other register, the counter, the prescaler, the alarm value,
// the time marker, the backup entries and the clock source, as they were.
void TestDeinitializationDisarmsAlarmOnly() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	ArmAdapter(rtc);

	uint32 counterBefore = simCounter;
	uint32 prescalerHighBefore = simRtc.PRLH.stored;
	uint32 prescalerLowBefore = simRtc.PRLL.stored;
	uint32 alarmHighBefore = simRtc.ALRH.stored;
	uint32 alarmLowBefore = simRtc.ALRL.stored;
	uint32 backupBefore[43] = {};
	for (uint8 entry = 0; entry < 43; ++entry) {
		backupBefore[entry] = simDr[entry];
	}
	uint32 clockBefore = simRcc.BDCR;

	EXPECT(rtc.Deinitialization() == ResultStatus::ok);

	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) == 0);
	EXPECT((simRtc.CRL & RTC_CRL_ALRF) == 0);
	EXPECT_EQ(simCounter, counterBefore);
	EXPECT_EQ(simRtc.PRLH.stored, prescalerHighBefore);
	EXPECT_EQ(simRtc.PRLL.stored, prescalerLowBefore);
	EXPECT_EQ(simRtc.ALRH.stored, alarmHighBefore);
	EXPECT_EQ(simRtc.ALRL.stored, alarmLowBefore);
	EXPECT(simRcc.BDCR == clockBefore);
	for (uint8 entry = 0; entry < 43; ++entry) {
		EXPECT_EQ(simDr[entry], backupBefore[entry]);
	}

	// The user register 0 is DR2 (low half) and DR3 (high half). The adapter refuses reads after the call, so the entries
	// are checked in the register model.
	EXPECT(rtc.IsTimeSet());
	EXPECT_EQ(simDr[2], 0x5678U);
	EXPECT_EQ(simDr[3], 0x1234U);
	EXPECT_EQ(simBackupViolations, 0);
	EXPECT((simPwr.CR & PWR_CR_DBP) == 0);
}


// The after-hook runs once the alarm is off, and a failing before-hook stops the call before any write.
void TestHooksRunInOrderAndFailingBeforeChangesNothing() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	ArmAdapter(rtc);

	int beforeCount = 0;
	int afterCount = 0;
	bool alarmOffInAfter = false;
	ResultStatus beforeResult = ResultStatus::error;

	rtc.beforePeripheryDeinitialization = [&beforeCount, &beforeResult]() -> ResultStatus {
		beforeCount++;
		return beforeResult;
	};
	rtc.afterPeripheryDeinitialization = [&afterCount, &alarmOffInAfter]() -> ResultStatus {
		afterCount++;
		alarmOffInAfter = (simRtc.CRH & RTC_CRH_ALRIE) == 0;
		return ResultStatus::ok;
	};

	uint32 writesBefore = simRtcWrites;
	EXPECT(rtc.Deinitialization() == ResultStatus::error);
	EXPECT_EQ(beforeCount, 1);
	EXPECT_EQ(afterCount, 0);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) != 0);
	EXPECT_EQ(simRtcWrites, writesBefore);

	beforeResult = ResultStatus::ok;
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	EXPECT_EQ(beforeCount, 2);
	EXPECT_EQ(afterCount, 1);
	EXPECT(alarmOffInAfter);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) == 0);
}


// Without the PWR or BKP clock the RTC registers cannot be written, so the call returns notReady and changes nothing.
void TestClockNotReadyChangesNothing() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	ArmAdapter(rtc);

	simApb1Enabled = 0;
	EXPECT(rtc.Deinitialization() == ResultStatus::notReady);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) != 0);

	simApb1Enabled = LL_APB1_GRP1_PERIPH_BKP | LL_APB1_GRP1_PERIPH_PWR;
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) == 0);
}


// A RTOFF that never sets makes the configuration sequence time out. The call returns timeout, and the state stays
// initialized, so the destructor still disarms the alarm later.
void TestTimeoutKeepsStateInitialized() {
	ResetWithClock();

	int afterCount = 0;
	{
		Rtc rtc(RTC, 32768);
		ArmAdapter(rtc);
		rtc.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};

		simRtc.CRL &= ~RTC_CRL_RTOFF;
		EXPECT(rtc.Deinitialization() == ResultStatus::timeout);
		EXPECT_EQ(afterCount, 0);
		EXPECT((simRtc.CRH & RTC_CRH_ALRIE) != 0);

		simRtc.CRL |= RTC_CRL_RTOFF;
	}

	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) == 0);
	EXPECT_EQ(afterCount, 1);
}


// After the call, every operation that returns a status returns noInit, and none of them writes the RTC or the backup domain.
void TestOperationsReturnNoInitAfterDeinitialization() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	ArmAdapter(rtc);
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);

	uint32 writesBefore = simRtcWrites;
	uint32 backupWritesBefore = simBackupWrites;
	uint32 counterBefore = simCounter;

	EXPECT(rtc.SetDateTime(MakeDate(2025, 1, 1, 0, 0, 0)) == ResultStatus::noInit);
	EXPECT(rtc.GetDateTime().Error() == ResultStatus::noInit);
	EXPECT(rtc.SetAlarm(0, MakeAlarm(MakeDate(2024, 5, 17, 10, 21, 0))) == ResultStatus::noInit);
	EXPECT(rtc.DisableAlarm(0) == ResultStatus::noInit);
	EXPECT(rtc.SetWakeupTimer(1000) == ResultStatus::noInit);
	EXPECT(rtc.DisableWakeupTimer() == ResultStatus::noInit);
	EXPECT(rtc.WriteBackupRegister(0, 1U) == ResultStatus::noInit);
	EXPECT(rtc.ReadBackupRegister(0).Error() == ResultStatus::noInit);

	EXPECT_EQ(simRtcWrites, writesBefore);
	EXPECT_EQ(simBackupWrites, backupWritesBefore);
	EXPECT_EQ(simCounter, counterBefore);
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) == 0);
}


// SetParameters() brings the RTC back: the prescaler is written again and the operations work.
void TestSetParametersRestoresOperations() {
	ResetWithClock();
	Rtc rtc(RTC, 32768);
	ArmAdapter(rtc);
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);

	EXPECT(rtc.SetParameters(Rtc::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(simRtc.PRLL.stored, 32767);
	EXPECT(rtc.SetDateTime(MakeDate(2024, 5, 17, 10, 20, 30)) == ResultStatus::ok);
	EXPECT(rtc.SetAlarm(0, MakeAlarm(MakeDate(2024, 5, 17, 10, 21, 0))) == ResultStatus::ok);
	EXPECT(rtc.WriteBackupRegister(0, 7U) == ResultStatus::ok);
	EXPECT(rtc.GetDateTime().IsOk());
}


// A never-initialized adapter's destructor does nothing, and an adapter that is already deinitialized does not run the
// hooks again when it is destroyed.
void TestDestructorTurnsOffOnlyAnInitializedAdapter() {
	ResetWithClock();

	simRtc.CRH |= RTC_CRH_ALRIE;
	int afterCount = 0;
	{
		Rtc neverInitialized(RTC, 32768);
		neverInitialized.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};
	}
	EXPECT((simRtc.CRH & RTC_CRH_ALRIE) != 0);
	EXPECT_EQ(afterCount, 0);

	{
		Rtc deinitialized(RTC, 32768);
		ArmAdapter(deinitialized);
		deinitialized.afterPeripheryDeinitialization = [&afterCount]() -> ResultStatus {
			afterCount++;
			return ResultStatus::ok;
		};
		EXPECT(deinitialized.Deinitialization() == ResultStatus::ok);
		EXPECT_EQ(afterCount, 1);
	}
	EXPECT_EQ(afterCount, 1);
}


}


int main() {
	TestDeinitializationDisarmsAlarmOnly();
	TestHooksRunInOrderAndFailingBeforeChangesNothing();
	TestClockNotReadyChangesNothing();
	TestTimeoutKeepsStateInitialized();
	TestOperationsReturnNoInitAfterDeinitialization();
	TestSetParametersRestoresOperations();
	TestDestructorTurnsOffOnlyAnInitializedAdapter();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRtcDeinitializationF1: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRtcDeinitializationF1: all checks passed\n");
	return 0;
}
