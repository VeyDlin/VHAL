#include <DemoTimingTest/DemoTimingTest.h>
#include <Bsp.h>
#include <Adapter/Port/Nordic/NRF52/ClockMathNRF52.h>
#include <Adapter/Port/Nordic/NRF52/IwdgAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/RngAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/RtcAdapterNRF52.h>
#include <Adapter/Port/Nordic/NRF52/RtcCalendarNRF52.h>
#include <Adapter/Port/Nordic/NRF52/TimAdapterNRF52.h>
#include <Protocols/Rtt/RttChannel.h>
#include <array>
#include <cmath>
#include <span>


namespace DemoTimingTest {
namespace {


// The console: RTT channel 0, 4 KB up and 64 bytes down. System::console writes to it through the handler set in Run.
RttChannel<4096, 64> rtt;

// The adapters under test: TIMER1, RTC1 and the RNG. The watchdog is made in its phase, since the phase never returns.
TimAdapterNRF52 timer(NRF_TIMER1);
RtcAdapterNRF52 rtc(NRF_RTC1);

// The count of the checks that held and of the checks that failed.
uint32 passCount = 0;
uint32 failCount = 0;

// The DWT cycle counter runs on the core clock. The TIMER runs on 16 MHz, so one TIMER tick is this many core cycles.
constexpr uint32 timerTickCycles = 4U;

// The TIMER period of the periodic tests, in ticks. At each prescaler the period is about 10 ms: 160000 ticks at 16 MHz, 10000 at 1 MHz and
// 312 at 31250 Hz. The interval in core cycles is period * 2^prescaler * 4, which is 640000 cycles for the first two and 638976 for the last.
constexpr uint32 periodicPeriod16MHz = 160000U;
constexpr uint32 periodicPeriod1MHz = 10000U;
constexpr uint32 periodicPeriod31kHz = 312U;

// The intervals measured in each periodic run. The mean of these, and every one of them, must be within the limit below of the expected interval.
constexpr uint32 intervalsMeasured = 50U;

// The limit on an interval, in parts per million of the expected interval: 10000 ppm (1 %). The interrupt entry takes tens of cycles of an
// interval of hundreds of thousands, and both clocks come from the same 32 MHz high-frequency crystal, so a 1 % limit is far above the noise
// and far below a wrong prescaler (a factor of 2).
constexpr uint64 intervalLimitPpm = 10000ULL;

// The stamps of the update and compare events, taken in the interrupt from the DWT cycle counter.
constexpr uint32 stampCapacity = intervalsMeasured + 2U;
volatile uint32 updateStamps[stampCapacity];
volatile uint32 updateCount = 0;
volatile uint32 compareStamps[stampCapacity];
volatile uint32 compareCount = 0;
volatile uint32 oneShotCount = 0;

// The RTC: the alarm and the wakeup, as their callbacks record them.
volatile uint32 alarmCount = 0;
volatile uint8 alarmIndexSeen = 0;
volatile uint8 alarmSecondSeen = 0;
volatile uint32 alarmMicrosecondsSeen = 0;
volatile uint32 wakeupCount = 0;

// The RTC rate limit: 1000 ppm (0.1 %). The RC oscillator is the default source, and its accuracy is a few hundred ppm, so the limit is
// wide enough for it and tight enough to show a wrong clock (a prescaler error is 1 in 2 or more). A board on the crystal can tighten it.
constexpr int64 rtcRateLimitPpm = 1000;

// The RNG buffer: 64 KB of random bytes, in static storage.
std::array<uint8, 65536> randomBytes{};


// The console of System, which the handler routes to rtt.
Console& Out() {
	return System::console;
}


// Prints a result line, PASS or FAIL, and counts it.
void Report(const char* name, bool pass) {
	if (pass) {
		passCount++;
	} else {
		failCount++;
	}

	Out() << (pass ? "PASS " : "FAIL ") << name << Console::endl;
}


// Prints a value of thousandths as a decimal number with three digits after the point: 127500 is 127.500.
void PrintThousandths(uint64 thousandths) {
	Out() << (thousandths / 1000U) << ".";
	uint64 fraction = thousandths % 1000U;
	if (fraction < 100U) {
		Out() << "0";
	}
	if (fraction < 10U) {
		Out() << "0";
	}
	Out() << fraction;
}


// The absolute difference of two counts.
uint64 Distance(uint64 first, uint64 second) {
	return first > second ? first - second : second - first;
}


// True when actual is within ppm parts per million of expected.
bool WithinPpm(uint64 actual, uint64 expected, uint64 ppm) {
	return Distance(actual, expected) * 1000000ULL <= expected * ppm;
}


// Busy-waits for cycles of the DWT counter.
void WaitCycles(uint32 cycles) {
	uint32 start = System::GetCoreTick();
	while (System::GetCoreTick() - start < cycles) {
	}
}


// The calendar as a count of microseconds from the epoch, so two readings can be subtracted.
uint64 MicrosecondsOf(const RtcAdapterNRF52::DateTime& dateTime) {
	RtcCalendarNRF52::CalendarTime time;
	time.year = dateTime.year;
	time.month = dateTime.month;
	time.day = dateTime.day;
	time.hours = dateTime.hours;
	time.minutes = dateTime.minutes;
	time.seconds = dateTime.seconds;
	return RtcCalendarNRF52::SecondsFromEpoch(time) * 1000000ULL + dateTime.microseconds;
}


// The TIMER update events, one per period: the stamps of the first intervalsMeasured + 1 are kept.
void OnUpdate() {
	if (updateCount < stampCapacity) {
		updateStamps[updateCount] = System::GetCoreTick();
	}
	updateCount = updateCount + 1U;
}


// Checks one periodic run: the mean and every interval against the expected interval, within the limit above.
void CheckPeriodicIntervals(const char* label, uint32 expectedCycles) {
	uint32 mean = (updateStamps[intervalsMeasured] - updateStamps[0]) / intervalsMeasured;
	bool meanOk = WithinPpm(mean, expectedCycles, intervalLimitPpm);

	bool everyOk = true;
	uint64 worstPpm = 0;
	for (uint32 index = 0; index < intervalsMeasured; index++) {
		uint32 interval = updateStamps[index + 1U] - updateStamps[index];
		if (!WithinPpm(interval, expectedCycles, intervalLimitPpm)) {
			everyOk = false;
		}
		uint64 deviation = Distance(interval, expectedCycles) * 1000000ULL / expectedCycles;
		if (deviation > worstPpm) {
			worstPpm = deviation;
		}
	}

	Out() << label << ": mean " << mean << " cycles, expected " << expectedCycles << ", worst " << worstPpm << " ppm" << Console::endl;
	Report(label, meanOk && everyOk);
}


// One periodic run at a prescaler and period: intervalsMeasured intervals of the update event, against the expected interval.
void RunPeriodic(const char* label, uint32 prescaler, uint32 period) {
	uint32 expectedCycles = period * (1U << prescaler) * timerTickCycles;

	TimAdapterNRF52::Parameters parameters;
	parameters.division = TimAdapterNRF52::ClockDivision::D1;
	parameters.prescaler = static_cast<uint16>(prescaler);
	parameters.period = period;
	parameters.mode = TimAdapterNRF52::Counter::Periodic;
	Report("TIMER SetParameters periodic", timer.SetParameters(parameters) == ResultStatus::ok);

	timer.SetOnUpdateEvent([]() {
		OnUpdate();
	});
	Report("TIMER EnableInterrupt compare 0", timer.EnableInterrupt({ TimAdapterNRF52::Interrupt::Compare0 }) == ResultStatus::ok);

	updateCount = 0;
	timer.EnableCounter(true);
	uint32 budget = expectedCycles * (stampCapacity + 4U);
	uint32 start = System::GetCoreTick();
	while (updateCount < stampCapacity && System::GetCoreTick() - start < budget) {
	}
	timer.EnableCounter(false);
	timer.DisableInterrupt({ TimAdapterNRF52::Interrupt::Compare0 });

	if (updateCount < stampCapacity) {
		Report(label, false);
		return;
	}

	CheckPeriodicIntervals(label, expectedCycles);
}


// The TIMER tests: the periodic interval at three prescalers, a one-shot, and the compare interrupt against the DWT counter.
void RunTimerTests() {
	NVIC_SetPriority(TIMER1_IRQn, 3U);
	NVIC_EnableIRQ(TIMER1_IRQn);

	RunPeriodic("TIMER periodic 10 ms at 16 MHz (prescaler 0)", 0U, periodicPeriod16MHz);
	RunPeriodic("TIMER periodic 10 ms at 1 MHz (prescaler 4)", 4U, periodicPeriod1MHz);
	RunPeriodic("TIMER periodic 10 ms at 31.25 kHz (prescaler 9)", 9U, periodicPeriod31kHz);

	// One-shot: one update event, at the period, and no second one after it.
	uint32 oneShotPeriod = periodicPeriod1MHz;
	uint32 oneShotExpected = oneShotPeriod * (1U << 4U) * timerTickCycles;
	TimAdapterNRF52::Parameters oneShotParameters;
	oneShotParameters.division = TimAdapterNRF52::ClockDivision::D1;
	oneShotParameters.prescaler = 4U;
	oneShotParameters.period = oneShotPeriod;
	oneShotParameters.mode = TimAdapterNRF52::Counter::OneShot;
	Report("TIMER SetParameters one-shot", timer.SetParameters(oneShotParameters) == ResultStatus::ok);

	updateCount = 0;
	timer.SetOnUpdateEvent([]() {
		OnUpdate();
	});
	timer.EnableInterrupt({ TimAdapterNRF52::Interrupt::Compare0 });
	uint32 oneShotStart = System::GetCoreTick();
	timer.EnableCounter(true);
	WaitCycles(oneShotExpected * 3U);
	timer.EnableCounter(false);
	timer.DisableInterrupt({ TimAdapterNRF52::Interrupt::Compare0 });

	uint32 oneShotFirst = updateCount > 0U ? updateStamps[0] : oneShotStart;
	bool oneShotOnce = updateCount == 1U;
	uint32 oneShotElapsed = oneShotFirst - oneShotStart;
	Out() << "TIMER one-shot: " << updateCount << " update event(s), first after " << oneShotElapsed << " cycles, expected " << oneShotExpected
		<< Console::endl;
	Report("TIMER one-shot: one update event at the period, then none", oneShotOnce && WithinPpm(oneShotElapsed, oneShotExpected, intervalLimitPpm));

	// Compare: a periodic run whose channel 1 compares at half the period. Its events come once a period, half a period after the update.
	uint32 comparePeriod = periodicPeriod1MHz;
	uint32 compareExpected = comparePeriod * (1U << 4U) * timerTickCycles;
	TimAdapterNRF52::Parameters compareParameters;
	compareParameters.division = TimAdapterNRF52::ClockDivision::D1;
	compareParameters.prescaler = 4U;
	compareParameters.period = comparePeriod;
	compareParameters.mode = TimAdapterNRF52::Counter::Periodic;
	Report("TIMER SetParameters compare", timer.SetParameters(compareParameters) == ResultStatus::ok);
	timer.SetCompare(TimAdapterNRF52::Channel::C1, comparePeriod / 2U);

	timer.SetOnOutputCompareEvent([](uint8 channel) {
		if (channel == 1U && compareCount < stampCapacity) {
			compareStamps[compareCount] = System::GetCoreTick();
		}
		if (channel == 1U) {
			compareCount = compareCount + 1U;
		}
	});
	updateCount = 0;
	compareCount = 0;
	timer.EnableInterrupt({ TimAdapterNRF52::Interrupt::Compare0, TimAdapterNRF52::Interrupt::Compare1 });
	uint32 compareStart = System::GetCoreTick();
	timer.EnableCounter(true);
	uint32 budget = compareExpected * (stampCapacity + 4U);
	while (updateCount < stampCapacity && System::GetCoreTick() - compareStart < budget) {
	}
	timer.EnableCounter(false);
	timer.DisableInterrupt({ TimAdapterNRF52::Interrupt::Compare0, TimAdapterNRF52::Interrupt::Compare1 });

	uint32 firstCompareOffset = compareStamps[0] - compareStart;
	uint32 compareSpacing = (compareStamps[intervalsMeasured - 1U] - compareStamps[0]) / (intervalsMeasured - 1U);
	Out() << "TIMER compare: " << compareCount << " events, first at " << firstCompareOffset << " cycles, spacing " << compareSpacing
		<< " cycles, expected " << compareExpected << Console::endl;
	bool compareCountOk = compareCount >= intervalsMeasured && compareCount <= intervalsMeasured + 2U;
	bool compareFirstOk = WithinPpm(firstCompareOffset, compareExpected / 2U, intervalLimitPpm);
	bool compareSpacingOk = WithinPpm(compareSpacing, compareExpected, intervalLimitPpm);
	Report("TIMER compare: one event a period, at half a period from the start", compareCountOk && compareFirstOk && compareSpacingOk);

	NVIC_DisableIRQ(TIMER1_IRQn);
}


// The RTC: the date and time, the rate against the DWT over two seconds, an alarm, the wakeup, and the overflow of the counter.
void RunRtcTests() {
	NVIC_SetPriority(RTC1_IRQn, 3U);
	NVIC_EnableIRQ(RTC1_IRQn);

	rtc.SetClockSource(RtcAdapterNRF52::ClockSource::Rc);
	RtcAdapterNRF52::Parameters rtcParameters;
	Report("RTC SetParameters", rtc.SetParameters(rtcParameters) == ResultStatus::ok);
	Report("RTC IsTimeSet is false before SetDateTime", !rtc.IsTimeSet());

	RtcAdapterNRF52::DateTime start;
	start.year = 2026U;
	start.month = 12U;
	start.day = 13U;
	start.hours = 23U;
	start.minutes = 59U;
	start.seconds = 58U;
	Report("RTC SetDateTime 2026-12-13 23:59:58", rtc.SetDateTime(start) == ResultStatus::ok && rtc.IsTimeSet());

	// The rate: the calendar's microseconds against the DWT's, over two seconds.
	Result<RtcAdapterNRF52::DateTime> rateStart = rtc.GetDateTime();
	uint32 rateStartCycles = System::GetCoreTick();
	WaitCycles(2U * System::GetCoreClock());
	Result<RtcAdapterNRF52::DateTime> rateEnd = rtc.GetDateTime();
	uint32 rateEndCycles = System::GetCoreTick();
	if (rateStart.IsOk() && rateEnd.IsOk()) {
		uint64 rtcMicroseconds = MicrosecondsOf(rateEnd.Value()) - MicrosecondsOf(rateStart.Value());
		uint64 dwtMicroseconds = static_cast<uint64>(rateEndCycles - rateStartCycles) * 1000000ULL / System::GetCoreClock();
		int64 errorPpm = (static_cast<int64>(rtcMicroseconds) - static_cast<int64>(dwtMicroseconds)) * 1000000LL / static_cast<int64>(dwtMicroseconds);
		Out() << "RTC over 2 s: " << rtcMicroseconds << " us of calendar against " << dwtMicroseconds << " us of DWT, error " << errorPpm << " ppm"
			<< Console::endl;
		Report("RTC rate against DWT over 2 s within 1000 ppm", errorPpm <= rtcRateLimitPpm && errorPpm >= -rtcRateLimitPpm);
	} else {
		Report("RTC rate against DWT over 2 s within 1000 ppm", false);
	}

	// The alarm: the second three seconds ahead, on the seconds field only. It must fire on that second, near its start.
	Result<RtcAdapterNRF52::DateTime> now = rtc.GetDateTime();
	uint8 targetSecond = static_cast<uint8>((now.Value().seconds + 3U) % 60U);
	RtcAdapterNRF52::Alarm alarm;
	alarm.time.seconds = targetSecond;
	alarm.match.minutes = false;
	alarm.match.hours = false;
	alarm.match.day = false;
	rtc.SetOnAlarm([](uint8 index) {
		Result<RtcAdapterNRF52::DateTime> fired = rtc.GetDateTime();
		alarmIndexSeen = index;
		alarmSecondSeen = fired.IsOk() ? fired.Value().seconds : static_cast<uint8>(0xFFU);
		alarmMicrosecondsSeen = fired.IsOk() ? fired.Value().microseconds : 0xFFFFFFFFU;
		alarmCount = alarmCount + 1U;
	});
	Report("RTC SetAlarm on the seconds field", rtc.SetAlarm(0U, alarm) == ResultStatus::ok);
	uint32 alarmStart = System::GetCoreTick();
	while (alarmCount == 0U && System::GetCoreTick() - alarmStart < 5U * System::GetCoreClock()) {
	}
	Report("RTC alarm fires once, on its second, within 10 ms of the second", alarmCount == 1U && alarmSecondSeen == targetSecond &&
		alarmMicrosecondsSeen < 10000U && alarmIndexSeen == 0U);
	Report("RTC DisableAlarm", rtc.DisableAlarm(0U) == ResultStatus::ok);

	// The wakeup: every 100 ms, so one second holds ten of them, give or take the one at the start.
	rtc.SetOnWakeup([]() {
		wakeupCount = wakeupCount + 1U;
	});
	Report("RTC SetWakeupTimer 100 ms", rtc.SetWakeupTimer(100U) == ResultStatus::ok);
	uint32 wakeupStart = System::GetCoreTick();
	WaitCycles(System::GetCoreClock());
	Report("RTC DisableWakeupTimer", rtc.DisableWakeupTimer() == ResultStatus::ok);
	Out() << "RTC wakeup: " << wakeupCount << " in 1 s, from " << wakeupStart << Console::endl;
	Report("RTC wakeup every 100 ms gives 10 in 1 s (9 to 11)", wakeupCount >= 9U && wakeupCount <= 11U);

	// The overflow: the counter is set to 0xFFFFF0 (TASKS_TRIGOVRFLW, nrf52840.h), so the calendar jumps forward by the ticks that remain to
	// it. The wrap to zero then comes 16 ticks later, and the software must count it. The expected advance is the DWT time plus the jump.
	Result<RtcAdapterNRF52::DateTime> beforeOverflow = rtc.GetDateTime();
	uint32 counterBefore = NRF_RTC1->COUNTER & ClockMathNRF52::rtcCounterMask;
	uint32 overflowStartCycles = System::GetCoreTick();
	NRF_RTC1->TASKS_TRIGOVRFLW = RTC_TASKS_TRIGOVRFLW_TASKS_TRIGOVRFLW_Trigger;
	WaitCycles(System::GetCoreClock());
	Result<RtcAdapterNRF52::DateTime> afterOverflow = rtc.GetDateTime();
	uint32 overflowEndCycles = System::GetCoreTick();
	if (beforeOverflow.IsOk() && afterOverflow.IsOk()) {
		uint64 jumpTicks = (0xFFFFF0U - counterBefore + ClockMathNRF52::rtcCounterSpan) & ClockMathNRF52::rtcCounterMask;
		uint64 expectedMicroseconds = static_cast<uint64>(overflowEndCycles - overflowStartCycles) * 1000000ULL / System::GetCoreClock() +
			jumpTicks * 1000000ULL / 32768ULL;
		uint64 actualMicroseconds = MicrosecondsOf(afterOverflow.Value()) - MicrosecondsOf(beforeOverflow.Value());
		Out() << "RTC overflow: jump " << jumpTicks << " ticks, calendar " << actualMicroseconds << " us, expected " << expectedMicroseconds
			<< " us" << Console::endl;
		Report("RTC counter wrap counted in software: calendar across the wrap within 2 ms",
			Distance(actualMicroseconds, expectedMicroseconds) <= 2000ULL);
	} else {
		Report("RTC counter wrap counted in software: calendar across the wrap within 2 ms", false);
	}

	rtc.SetOnWakeup(nullptr);
	rtc.SetOnAlarm(nullptr);
	NVIC_DisableIRQ(RTC1_IRQn);
}


// The RNG: 64 KB of bytes, the rate in Mbit/s, the byte histogram and its mean and chi-square, and the runs above and below the median.
void RunRngTests() {
	RngAdapterNRF52 rng(NRF_RNG);
	RngAdapterNRF52::Parameters rngParameters;
	Report("RNG SetParameters", rng.SetParameters(rngParameters) == ResultStatus::ok);

	uint32 fillStart = System::GetCoreTick();
	ResultStatus fill = rng.Fill(std::span<uint8>(randomBytes));
	uint32 fillCycles = System::GetCoreTick() - fillStart;
	Report("RNG Fill 64 KB", fill == ResultStatus::ok);
	if (fill != ResultStatus::ok) {
		return;
	}

	// The rate: 524288 bits over the cycles of the fill, in Mbit/s printed in thousandths.
	uint64 bits = static_cast<uint64>(randomBytes.size()) * 8ULL;
	uint64 bitsPerSecond = bits * System::GetCoreClock() / fillCycles;
	Out() << "RNG rate: ";
	PrintThousandths(bitsPerSecond / 1000ULL);
	Out() << " Mbit/s (bias correction on, " << fillCycles << " cycles)" << Console::endl;

	// The histogram, the mean and the chi-square of 256 bins against the uniform expectation of 256 each.
	std::array<uint32, 256> histogram{};
	uint64 sum = 0;
	uint32 highCount = 0;
	for (uint8 value : randomBytes) {
		histogram[value]++;
		sum += value;
		if (value >= 128U) {
			highCount++;
		}
	}

	// The mean of uniform bytes is 127.5 and its standard deviation over 65536 is 0.289, so 1.5 is 5 sigma: limit 1.5 either side.
	uint64 meanThousandths = sum * 1000ULL / randomBytes.size();
	Out() << "RNG mean: ";
	PrintThousandths(meanThousandths);
	Out() << Console::endl;
	int64 meanError = static_cast<int64>(meanThousandths) - 127500LL;
	Report("RNG mean within 1.5 of 127.5", meanError <= 1500LL && meanError >= -1500LL);

	// The chi-square of 255 degrees of freedom has mean 255 and deviation 22.6. Its 5 sigma band is 142 to 368.
	uint64 squares = 0;
	for (uint32 count : histogram) {
		int64 difference = static_cast<int64>(count) - 256LL;
		squares += static_cast<uint64>(difference * difference);
	}
	uint64 chiSquare = squares / 256ULL;
	Out() << "RNG chi-square over 256 bins: " << chiSquare << " (5 sigma band 142 to 368)" << Console::endl;
	Report("RNG byte histogram chi-square within 142 to 368", chiSquare >= 142U && chiSquare <= 368U);

	// The runs test above and below the median: the number of runs of one side of 128 against its expectation, within 5 sigma.
	uint64 total = randomBytes.size();
	uint64 above = highCount;
	uint64 below = total - above;
	uint64 runs = 1U;
	bool previous = randomBytes[0] >= 128U;
	for (uint64 index = 1U; index < total; index++) {
		bool current = randomBytes[index] >= 128U;
		if (current != previous) {
			runs++;
		}
		previous = current;
	}

	double expectedRuns = 2.0 * static_cast<double>(above) * static_cast<double>(below) / static_cast<double>(total) + 1.0;
	double varianceRuns = 2.0 * static_cast<double>(above) * static_cast<double>(below) *
		(2.0 * static_cast<double>(above) * static_cast<double>(below) - static_cast<double>(total)) /
		(static_cast<double>(total) * static_cast<double>(total) * static_cast<double>(total - 1U));
	// The limit is 5 sigma, compared as a square so that no square root is needed on the target.
	double deviation = static_cast<double>(runs) - expectedRuns;
	double squaredDeviation = deviation * deviation;
	Out() << "RNG runs above and below 128: " << runs << " runs, expected " << static_cast<uint64>(expectedRuns) << Console::endl;
	Report("RNG runs above and below the median within 5 sigma", squaredDeviation <= 25.0 * varianceRuns);
}


#if defined(VHAL_TIMING_TEST_WDT)
// The watchdog phase: started with a 2 s deadline, fed for 3 s, then not fed, so the reset comes about 2 s later. It never returns.
[[noreturn]] void RunWatchdogPhase() {
	IwdgAdapterNRF52 iwdg(NRF_WDT);
	IwdgAdapterNRF52::Parameters watchdogParameters;
	watchdogParameters.minDeadlineMs = 2000U;
	Report("WDT SetParameters 2 s", iwdg.SetParameters(watchdogParameters) == ResultStatus::ok);
	iwdg.Start();

	uint32 feedStart = System::GetCoreTick();
	while (System::GetCoreTick() - feedStart < 3U * System::GetCoreClock()) {
		iwdg.Reset();
		WaitCycles(System::GetCoreClock() / 10U);
	}

	Out() << "WDT: fed for 3 s, now not fed; the watchdog resets the chip about 2 s after the last feed" << Console::endl;
	while (true) {
	}
}
#endif


}
}


extern "C" void TIMER1_IRQHandler(void) {
	DemoTimingTest::timer.IrqHandler();
}


extern "C" void RTC1_IRQHandler(void) {
	DemoTimingTest::rtc.IrqHandler();
}


namespace DemoTimingTest {


void Run() {
	rtt.Start();
	System::SetWriteHandler([](const char* text, size_t length) {
		rtt.Write(text, length);
	});
	System::SetReadHandler([]() -> int {
		return rtt.Read();
	});

	Out() << "nRF52840 timing self-test" << Console::endl;

	// The reset reason is read and cleared, so the next boot shows only the reset that happened since. A watchdog reset ends the run here.
	uint32 resetReason = NRF_POWER->RESETREAS;
	NRF_POWER->RESETREAS = resetReason;
	Out() << "reset reason: 0x" << Print::Format::Hex << resetReason << Print::Format::Dec << Console::endl;

#if defined(VHAL_TIMING_TEST_WDT)
	if ((resetReason & POWER_RESETREAS_DOG_Msk) != 0U) {
		Report("reset came from the watchdog", true);
		Out() << "summary: " << passCount << " passed, " << failCount << " failed" << Console::endl;
		return;
	}
#endif

	RunTimerTests();
	RunRtcTests();
	RunRngTests();

	Out() << "summary: " << passCount << " passed, " << failCount << " failed" << Console::endl;

#if defined(VHAL_TIMING_TEST_WDT)
	RunWatchdogPhase();
#endif
}


}
