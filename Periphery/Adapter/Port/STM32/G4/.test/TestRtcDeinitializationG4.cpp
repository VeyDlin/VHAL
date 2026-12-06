#include <Stm32G4RtcSim.h>
#include <VHAL.h>
#include <Adapter/Port/STM32/G4/RTCAdapterG4.h>
#include <cstdio>
#include <vector>


// Host tests of the G4 RTC adapter's Deinitialization(). The adapter disables its two alarms and the wakeup timer with their interrupts.
// LL_RTC_DeInit() is not called, because it clears the calendar; the calendar and the TAMP backup registers must come out as they went
// in. The register model is in shim/Stm32G4RtcSim.h.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRtcDeinitializationG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


constexpr uint32 RtcClockHz = 32768;
constexpr uint32 CalendarTime = 0x00123456U;
constexpr uint32 CalendarDate = 0x00240101U;
constexpr uint32 AlarmEnableBits = SimCrAlrae | SimCrAlrbe | SimCrWute;
constexpr uint32 InterruptEnableBits = SimCrAlraie | SimCrAlrbie | SimCrWutie;
constexpr uint32 WritableBits = SimIcsrAlrawf | SimIcsrAlrbwf | SimIcsrWutwf;


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class RtcStateProbe: public RTCAdapterG4 {
public:
	RtcStateProbe(RTC_TypeDef *rtc): RTCAdapterG4(rtc, RtcClockHz) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


// The calendar is set, the alarm and wakeup registers hold their values, the flags are writable, and the backup domain is locked.
void ResetCase() {
	simRtcClockEnabled = true;
	simBackupAccess = false;
	simRtcDeInitCalls = 0;
	simTamp = TAMP_TypeDef{};
	simTamp.BKP0R = 0xA5A5A5A5U;
	simTamp.BKP3R = 0x3C3C3C3CU;
	simTamp.BKP31R = 0x5A5A5A5AU;
	simExtiPending = 0;
}


void ResetRegisters(RTC_TypeDef& rtc) {
	rtc = RTC_TypeDef{};
	rtc.TR = CalendarTime;
	rtc.DR = CalendarDate;
	rtc.ICSR = WritableBits;
}


void Bind(RtcStateProbe& rtc) {
	EXPECT(rtc.SetParameters(RTCAdapterG4::Parameters{}) == ResultStatus::ok);
}


RTCAdapterG4::Alarm MorningAlarm() {
	RTCAdapterG4::Alarm alarm;
	alarm.time.hours = 7;
	alarm.time.minutes = 30;
	alarm.time.seconds = 0;
	alarm.time.day = 1;
	alarm.match.seconds = true;
	alarm.match.minutes = true;
	alarm.match.hours = true;
	return alarm;
}


// The alarms and the wakeup timer are armed, and then turned off. The calendar, the backup registers and the backup-domain lock are
// the same as before the call. The alarm and wakeup registers keep their values, and no LL_RTC_DeInit() call is made.
void TestCalendarAndBackupRegistersUntouched() {
	ResetCase();
	RTC_TypeDef rtc;
	ResetRegisters(rtc);
	RtcStateProbe adapter(&rtc);
	Bind(adapter);
	EXPECT(adapter.SetAlarm(0, MorningAlarm()) == ResultStatus::ok);
	EXPECT(adapter.SetAlarm(1, MorningAlarm()) == ResultStatus::ok);
	EXPECT(adapter.SetWakeupTimer(1000) == ResultStatus::ok);
	EXPECT((rtc.CR & AlarmEnableBits) == AlarmEnableBits);
	uint32 alarmARegister = rtc.ALRMAR;
	uint32 alarmBRegister = rtc.ALRMBR;

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(simRtcDeInitCalls == 0);
	EXPECT(rtc.TR == CalendarTime);
	EXPECT(rtc.DR == CalendarDate);
	EXPECT(simTamp.BKP0R == 0xA5A5A5A5U);
	EXPECT(simTamp.BKP3R == 0x3C3C3C3CU);
	EXPECT(simTamp.BKP31R == 0x5A5A5A5AU);
	EXPECT(simBackupAccess == false);
	EXPECT(rtc.ALRMAR == alarmARegister);
	EXPECT(rtc.ALRMBR == alarmBRegister);
	EXPECT(adapter.State() == IAdapter::PeripheryState::deinitialized);
}


// Only the alarm enables, the wakeup enable and their interrupt enables are cleared. The other bits of the control register stay.
void TestOnlyAlarmsWakeupAndTheirInterruptsAreOff() {
	ResetCase();
	RTC_TypeDef rtc;
	ResetRegisters(rtc);
	RtcStateProbe adapter(&rtc);
	Bind(adapter);
	EXPECT(adapter.SetAlarm(0, MorningAlarm()) == ResultStatus::ok);
	EXPECT(adapter.SetWakeupTimer(1000) == ResultStatus::ok);
	uint32 otherBit = 1U << 3;
	rtc.CR |= otherBit;

	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT((rtc.CR & AlarmEnableBits) == 0);
	EXPECT((rtc.CR & InterruptEnableBits) == 0);
	EXPECT((rtc.CR & otherBit) != 0);
}


// After the call every operation that returns a status returns noInit, and none of them touches the registers or the backup registers.
// A following SetParameters() brings the adapter back.
void TestOperationsRefusedUntilSetParameters() {
	ResetCase();
	RTC_TypeDef rtc;
	ResetRegisters(rtc);
	RtcStateProbe adapter(&rtc);
	Bind(adapter);
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);

	RTC_TypeDef before = rtc;
	uint32 backupBefore = simTamp.BKP0R;

	EXPECT(adapter.SetDateTime(RTCAdapterG4::DateTime{}) == ResultStatus::noInit);
	EXPECT(adapter.GetDateTime().IsErr());
	EXPECT(adapter.GetDateTime().Error() == ResultStatus::noInit);
	EXPECT(adapter.SetAlarm(0, MorningAlarm()) == ResultStatus::noInit);
	EXPECT(adapter.DisableAlarm(0) == ResultStatus::noInit);
	EXPECT(adapter.SetWakeupTimer(1000) == ResultStatus::noInit);
	EXPECT(adapter.DisableWakeupTimer() == ResultStatus::noInit);
	EXPECT(adapter.WriteBackupRegister(0, 0x12345678U) == ResultStatus::noInit);
	EXPECT(adapter.ReadBackupRegister(0).IsErr());
	EXPECT(adapter.ReadBackupRegister(0).Error() == ResultStatus::noInit);

	EXPECT(rtc.TR == before.TR);
	EXPECT(rtc.DR == before.DR);
	EXPECT(rtc.CR == before.CR);
	EXPECT(rtc.ICSR == before.ICSR);
	EXPECT(rtc.ALRMAR == before.ALRMAR);
	EXPECT(simTamp.BKP0R == backupBefore);
	EXPECT(simRtcDeInitCalls == 0);

	Bind(adapter);
	EXPECT(adapter.State() == IAdapter::PeripheryState::initialized);
	EXPECT(adapter.WriteBackupRegister(3, 0x77U) == ResultStatus::ok);
	EXPECT(simTamp.BKP3R == 0x77U);
}


// Without the RTC clock the disabling writes are not made: the call returns notReady and the registers stay. The next call with
// the clock on turns the alarm off.
void TestRefusedWithoutRtcClock() {
	ResetCase();
	RTC_TypeDef rtc;
	ResetRegisters(rtc);
	RtcStateProbe adapter(&rtc);
	Bind(adapter);
	EXPECT(adapter.SetAlarm(0, MorningAlarm()) == ResultStatus::ok);
	simRtcClockEnabled = false;
	RTC_TypeDef before = rtc;

	EXPECT(adapter.Deinitialization() == ResultStatus::notReady);
	EXPECT(adapter.State() == IAdapter::PeripheryState::initialized);
	EXPECT(rtc.CR == before.CR);

	simRtcClockEnabled = true;
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT((rtc.CR & SimCrAlrae) == 0);
}


// The hooks run in order around the part's work. A failing before-hook changes nothing: the alarm stays armed and the adapter stays
// initialized.
void TestHooksRunInOrderAndFailingBeforeHookChangesNothing() {
	ResetCase();
	RTC_TypeDef rtc;
	ResetRegisters(rtc);
	RtcStateProbe adapter(&rtc);
	Bind(adapter);
	EXPECT(adapter.SetAlarm(0, MorningAlarm()) == ResultStatus::ok);

	std::vector<int> order;
	adapter.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	adapter.afterPeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(3);
		return ResultStatus::ok;
	};
	EXPECT(adapter.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);

	ResetCase();
	RTC_TypeDef other;
	ResetRegisters(other);
	RtcStateProbe failing(&other);
	Bind(failing);
	EXPECT(failing.SetAlarm(0, MorningAlarm()) == ResultStatus::ok);
	RTC_TypeDef before = other;
	failing.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::busy; };

	EXPECT(failing.Deinitialization() == ResultStatus::busy);
	EXPECT(other.CR == before.CR);
	EXPECT(failing.State() == IAdapter::PeripheryState::initialized);
}


// A never-initialized adapter's destructor leaves the alarm enable alone. An initialized adapter's destructor turns the alarm off and
// keeps the calendar.
void TestDestructorDeinitializesInitializedAdapterOnly() {
	ResetCase();
	RTC_TypeDef rtc;
	ResetRegisters(rtc);
	rtc.CR |= SimCrAlrae;
	{
		RtcStateProbe never(&rtc);
	}
	EXPECT((rtc.CR & SimCrAlrae) != 0);
	EXPECT(simRtcDeInitCalls == 0);

	{
		RtcStateProbe initialized(&rtc);
		Bind(initialized);
		EXPECT(initialized.SetAlarm(0, MorningAlarm()) == ResultStatus::ok);
	}
	EXPECT((rtc.CR & SimCrAlrae) == 0);
	EXPECT(rtc.TR == CalendarTime);
	EXPECT(rtc.DR == CalendarDate);
	EXPECT(simRtcDeInitCalls == 0);
}


}


int main() {
	TestCalendarAndBackupRegistersUntouched();
	TestOnlyAlarmsWakeupAndTheirInterruptsAreOff();
	TestOperationsRefusedUntilSetParameters();
	TestRefusedWithoutRtcClock();
	TestHooksRunInOrderAndFailingBeforeHookChangesNothing();
	TestDestructorDeinitializesInitializedAdapterOnly();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRtcDeinitializationG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRtcDeinitializationG4: all checks passed\n");
	return 0;
}
