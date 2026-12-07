#include <Stm32G4RtcSim.h>
#include <VHAL.h>
#include <Adapter/Port/STM32/G4/RTCAdapterG4.h>
#include <cstdio>


// Host tests of the G4 RTC adapter's SetParameters(). The register model, with the init-mode entry count and the subsecond phase, is
// in shim/Stm32G4RtcSim.h. A repeated SetParameters() with the values the port already holds, or with only a new calibration, does not
// enter init mode: the calendar keeps running and its subsecond phase is kept. A clock that needs other prescalers enters init mode once.


namespace {


int failureCount = 0;


void Expect(bool condition, const char* expression, int line) {
	if (!condition) {
		failureCount++;
		std::fprintf(stderr, "TestRtcAdapterG4.cpp:%d: check failed: %s\n", line, expression);
	}
}


void ExpectEqual(unsigned long long actual, unsigned long long expected, const char* expression, int line) {
	if (actual != expected) {
		failureCount++;
		std::fprintf(stderr, "TestRtcAdapterG4.cpp:%d: %s is %llu, expected %llu\n", line, expression, actual, expected);
	}
}


#define EXPECT(condition) Expect(static_cast<bool>(condition), #condition, __LINE__)
#define EXPECT_EQ(actual, expected) ExpectEqual(static_cast<unsigned long long>(actual), static_cast<unsigned long long>(expected), #actual, __LINE__)


constexpr uint32 RtcClockHz = 32768;
constexpr uint32 CalendarTime = 0x00123456U;
constexpr uint32 CalendarDate = 0x00240101U;
// The phase of the subsecond counter that a test sets and expects to keep.
constexpr uint32 SubSecondPhase = 100;


// The state is readable by a test only through this probe, as the adapter keeps it protected.
class RtcStateProbe: public RTCAdapterG4 {
public:
	RtcStateProbe(RTC_TypeDef *rtc, uint32 clockHz): RTCAdapterG4(rtc, clockHz) { }

	IAdapter::PeripheryState State() const {
		return peripheryState;
	}
};


void ResetCase() {
	simRtcClockEnabled = true;
	simBackupAccess = false;
	simRtcInitModeEntries = 0;
	simRtcDeInitCalls = 0;
	simExtiPending = 0;
}


// A running calendar: the port is initialized, the calendar holds a time, and the subsecond counter is in the middle of a second.
void StartCalendar(RtcStateProbe &rtc, RTC_TypeDef &regs) {
	EXPECT(rtc.SetParameters(RTCAdapterG4::Parameters{}) == ResultStatus::ok);
	regs.TR = CalendarTime;
	regs.DR = CalendarDate;
	regs.SSR = SubSecondPhase;
}


// SetParameters() with the values the port already holds writes nothing that needs init mode, so the calendar is not paused.
void TestSetParametersWithSameValuesKeepsCalendarRunning() {
	ResetCase();
	RTC_TypeDef regs;
	RtcStateProbe rtc(&regs, RtcClockHz);
	StartCalendar(rtc, regs);
	uint32 entriesBefore = simRtcInitModeEntries;
	uint32 prerBefore = regs.PRER;
	uint32 calrBefore = regs.CALR;

	EXPECT(rtc.SetParameters(RTCAdapterG4::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(simRtcInitModeEntries, entriesBefore);
	EXPECT_EQ(regs.TR, CalendarTime);
	EXPECT_EQ(regs.DR, CalendarDate);
	EXPECT_EQ(regs.SSR, SubSecondPhase);
	EXPECT_EQ(regs.PRER, prerBefore);
	EXPECT_EQ(regs.CALR, calrBefore);
	EXPECT(rtc.State() == IAdapter::PeripheryState::initialized);
}


// The calibration is written outside init mode (CALR takes effect on the fly), so a new calibration alone does not pause the calendar.
void TestCalibrationChangeKeepsCalendarRunning() {
	ResetCase();
	RTC_TypeDef regs;
	RtcStateProbe rtc(&regs, RtcClockHz);
	StartCalendar(rtc, regs);
	uint32 entriesBefore = simRtcInitModeEntries;

	// -100000 ppb slows the clock by 100 ppm: 105 CALM counts over the 32 s window, no CALP pulse.
	RTCAdapterG4::Parameters parameters;
	parameters.calibrationPpb = -100000;
	EXPECT(rtc.SetParameters(parameters) == ResultStatus::ok);
	EXPECT_EQ(simRtcInitModeEntries, entriesBefore);
	EXPECT_EQ(regs.CALR & RTC_CALR_CALM_Msk, 105);
	EXPECT_EQ(regs.CALR & RTC_CALR_CALP, 0);
	EXPECT_EQ(regs.TR, CalendarTime);
	EXPECT_EQ(regs.DR, CalendarDate);
	EXPECT_EQ(regs.SSR, SubSecondPhase);
}


// A clock whose prescalers differ from the ones in place needs them written, so init mode is entered once, and the prescalers are
// those of the new clock.
void TestChangedClockFrequencyEntersInitModeOnce() {
	ResetCase();
	RTC_TypeDef regs;
	RtcStateProbe rtc(&regs, RtcClockHz);
	StartCalendar(rtc, regs);
	uint32 entriesBefore = simRtcInitModeEntries;

	// 32000 Hz is divided by 128 and 250, so the synchronous prescaler is 249 where the 32768 Hz clock has 255.
	RtcStateProbe other(&regs, 32000);
	EXPECT(other.SetParameters(RTCAdapterG4::Parameters{}) == ResultStatus::ok);
	EXPECT_EQ(simRtcInitModeEntries, entriesBefore + 1);
	EXPECT_EQ(LL_RTC_GetAsynchPrescaler(&regs), 127);
	EXPECT_EQ(LL_RTC_GetSynchPrescaler(&regs), 249);
}


}


int main() {
	TestSetParametersWithSameValuesKeepsCalendarRunning();
	TestCalibrationChangeKeepsCalendarRunning();
	TestChangedClockFrequencyEntersInitModeOnce();

	if (failureCount != 0) {
		std::fprintf(stderr, "TestRtcAdapterG4: %d check(s) failed\n", failureCount);
		return 1;
	}

	std::printf("TestRtcAdapterG4: all checks passed\n");
	return 0;
}
