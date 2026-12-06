#include <VHAL.h>
#include <Stm32F4RtcSim.h>
#include <Adapter/Port/STM32/F4/RTCAdapterF4.h>
#include <cstdio>
#include <vector>


// Host tests of the F4 RTC Deinitialization(). It turns the alarms, the wakeup timer and their interrupts off, and leaves the
// calendar, the backup registers and the EXTI and NVIC lines alone. The register model is in shim/Stm32F4RtcSim.h.


namespace {


int failureCount = 0;

RTC_TypeDef regs;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRtcDeinitializationF4.cpp:%d: check failed: %s\n", line, expression);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)


// The interrupt enables of the two alarms and the wakeup timer.
constexpr uint32 rtcInterruptBits = RTC_CR_ALRAIE | RTC_CR_ALRBIE | RTC_CR_WUTIE;


// The clock is on, and the alarm and wakeup registers are writable, as the hardware reports them after a reset.
void ResetCase() {
	regs = RTC_TypeDef();
	regs.ISR = RTC_ISR_ALRAWF | RTC_ISR_ALRBWF | RTC_ISR_WUTWF;
	simRtcClockEnabled = true;
	simRtcDeInitCalls = 0;
}


// Every operation that returns a status, as the caller reaches it.
void ExpectAllOperationsRefused(RTCAdapterF4& rtc) {
	RTCAdapterF4::DateTime dateTime{};
	dateTime.year = 2026;
	dateTime.month = 12;
	dateTime.day = 6;
	RTCAdapterF4::Alarm alarm{};
	alarm.time.day = 6;

	EXPECT(rtc.SetDateTime(dateTime) == ResultStatus::noInit);
	EXPECT(rtc.GetDateTime().IsErr());
	EXPECT(rtc.GetDateTime().Error() == ResultStatus::noInit);
	EXPECT(rtc.SetAlarm(0, alarm) == ResultStatus::noInit);
	EXPECT(rtc.DisableAlarm(0) == ResultStatus::noInit);
	EXPECT(rtc.SetWakeupTimer(1000) == ResultStatus::noInit);
	EXPECT(rtc.DisableWakeupTimer() == ResultStatus::noInit);
	EXPECT(rtc.WriteBackupRegister(0, 1) == ResultStatus::noInit);
	EXPECT(rtc.ReadBackupRegister(0).IsErr());
	EXPECT(rtc.ReadBackupRegister(0).Error() == ResultStatus::noInit);
}


// The call turns the alarm and wakeup interrupts off and leaves the calendar: LL_RTC_DeInit is never reached.
void TestDeinitializationStopsAlarmsAndWakeupOnly() {
	ResetCase();
	RTCAdapterF4 rtc(&regs, 32768);

	rtc.SetParameters(RTCAdapterF4::Parameters{});
	regs.CR |= rtcInterruptBits;

	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	EXPECT((regs.CR & rtcInterruptBits) == 0);
	EXPECT(simRtcDeInitCalls == 0);
}


// A step that fails returns its status, and the rest of the operations keep working: the state is still initialized.
void TestFailedStepLeavesStateAlone() {
	ResetCase();
	RTCAdapterF4 rtc(&regs, 32768);

	rtc.SetParameters(RTCAdapterF4::Parameters{});
	regs.ISR &= ~RTC_ISR_ALRAWF;

	EXPECT(rtc.Deinitialization() == ResultStatus::timeout);
	EXPECT(!rtc.ReadBackupRegister(0).IsErr());
}


// A clock that is off makes the call return notReady with nothing changed, as the port's other operations do.
void TestClockOffReturnsNotReadyAndChangesNothing() {
	ResetCase();
	RTCAdapterF4 rtc(&regs, 32768);

	rtc.SetParameters(RTCAdapterF4::Parameters{});
	regs.CR |= rtcInterruptBits;
	simRtcClockEnabled = false;

	EXPECT(rtc.Deinitialization() == ResultStatus::notReady);
	EXPECT((regs.CR & rtcInterruptBits) == rtcInterruptBits);
	EXPECT(!rtc.ReadBackupRegister(0).IsErr());
}


// The before-hook runs first and returns its error: nothing is changed and the after-hook does not run.
void TestFailingBeforeHookChangesNothing() {
	ResetCase();
	RTCAdapterF4 rtc(&regs, 32768);
	int afterCalls = 0;

	rtc.SetParameters(RTCAdapterF4::Parameters{});
	regs.CR |= rtcInterruptBits;
	rtc.beforePeripheryDeinitialization = []() -> ResultStatus { return ResultStatus::error; };
	rtc.afterPeripheryDeinitialization = [&afterCalls]() -> ResultStatus {
		afterCalls++;
		return ResultStatus::ok;
	};

	EXPECT(rtc.Deinitialization() == ResultStatus::error);
	EXPECT((regs.CR & rtcInterruptBits) == rtcInterruptBits);
	EXPECT(afterCalls == 0);
	EXPECT(!rtc.ReadBackupRegister(0).IsErr());
}


// The hooks run in order, and the after-hook sees the interrupts off.
void TestHooksRunAroundThePortPart() {
	ResetCase();
	RTCAdapterF4 rtc(&regs, 32768);
	std::vector<int> order;
	bool interruptsOffAtAfter = false;

	rtc.SetParameters(RTCAdapterF4::Parameters{});
	rtc.beforePeripheryDeinitialization = [&order]() -> ResultStatus {
		order.push_back(1);
		return ResultStatus::ok;
	};
	rtc.afterPeripheryDeinitialization = [&order, &interruptsOffAtAfter]() -> ResultStatus {
		order.push_back(3);
		interruptsOffAtAfter = (regs.CR & rtcInterruptBits) == 0;
		return ResultStatus::ok;
	};

	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	EXPECT(order.size() == 2 && order[0] == 1 && order[1] == 3);
	EXPECT(interruptsOffAtAfter);
}


// After Deinitialization() every operation that returns a status is refused.
void TestOperationsRefusedAfterDeinitialization() {
	ResetCase();
	RTCAdapterF4 rtc(&regs, 32768);

	rtc.SetParameters(RTCAdapterF4::Parameters{});
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);
	ExpectAllOperationsRefused(rtc);
}


// A SetParameters() after the deinitialization brings the operations back.
void TestSetParametersAfterDeinitializationWorksAgain() {
	ResetCase();
	RTCAdapterF4 rtc(&regs, 32768);

	rtc.SetParameters(RTCAdapterF4::Parameters{});
	EXPECT(rtc.Deinitialization() == ResultStatus::ok);

	EXPECT(rtc.SetParameters(RTCAdapterF4::Parameters{}) == ResultStatus::ok);
	EXPECT(rtc.DisableWakeupTimer() == ResultStatus::ok);
	EXPECT(!rtc.ReadBackupRegister(0).IsErr());
}


// A never-initialized adapter has nothing to turn off, so its destructor leaves the interrupt enables alone.
void TestNeverInitializedDestructorDoesNothing() {
	ResetCase();
	regs.CR = rtcInterruptBits;
	{
		RTCAdapterF4 rtc(&regs, 32768);
	}
	EXPECT(regs.CR == rtcInterruptBits);
	EXPECT(simRtcDeInitCalls == 0);
}


// An initialized adapter turns the alarm and wakeup interrupts off when it goes out of scope.
void TestInitializedDestructorTurnsInterruptsOff() {
	ResetCase();
	{
		RTCAdapterF4 rtc(&regs, 32768);
		rtc.SetParameters(RTCAdapterF4::Parameters{});
		regs.CR |= rtcInterruptBits;
	}
	EXPECT((regs.CR & rtcInterruptBits) == 0);
	EXPECT(simRtcDeInitCalls == 0);
}


}


int main() {
	TestDeinitializationStopsAlarmsAndWakeupOnly();
	TestFailedStepLeavesStateAlone();
	TestClockOffReturnsNotReadyAndChangesNothing();
	TestFailingBeforeHookChangesNothing();
	TestHooksRunAroundThePortPart();
	TestOperationsRefusedAfterDeinitialization();
	TestSetParametersAfterDeinitializationWorksAgain();
	TestNeverInitializedDestructorDoesNothing();
	TestInitializedDestructorTurnsInterruptsOff();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRtcDeinitializationF4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRtcDeinitializationF4: all checks passed\n");
	return 0;
}
