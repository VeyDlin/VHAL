#pragma once
#include <Adapter/RtcAdapter.h>
#include <Adapter/Port/Nordic/NRF52/ClockMathNRF52.h>
#include <Adapter/Port/Nordic/NRF52/LowFrequencyClockNRF52.h>
#include <Adapter/Port/Nordic/NRF52/RtcCalendarNRF52.h>
#include <nrf52840_peripherals.h>


using ARtc = class RtcAdapterNRF52;


// The RTC of the nRF52840 as the RTC part of RtcAdapter: alarms, the periodic wakeup and the calendar. The instance is a constructor
// argument: NRF_RTC0, NRF_RTC1 or NRF_RTC2. The adapter does not pick one: a BLE stack (the SoftDevice) owns RTC0 for its timing, so give
// RTC1 or RTC2 unless the stack is not used.
//
// The counter. The COUNTER register is 24 bits (nrf52840_bitfields.h RTC_COUNTER_COUNTER_Msk, 0xFFFFFF). It counts at the clock frequency
// divided by PRESCALER + 1, and it wraps to zero every 2^24 ticks, which is 512 s at 32.768 kHz. EVENTS_OVRFLW is set at each wrap, and the
// interrupt counts it, so the software knows the full count. The calendar and the alarms work in that 64-bit count.
//
// The prescaler. PRESCALER is 0, so one tick is 1/32768 s and one calendar second is exactly 32768 ticks. The register is 12 bits (up to 4096
// ticks per count), and a slower tick would give a coarser alarm and a calendar second that is not a whole number of ticks. The register
// is written only while the counter is stopped (nrf52840.h, the comment on PRESCALER), which is the first start of the adapter.
//
// The calendar. The RTC has no date, so the calendar is a count of seconds from 2000-01-01 00:00:00 held in RAM, and the ticks map onto it
// from the moment SetDateTime() ran. Years 2000 to 9999 are accepted. The calendar is lost at every reset and at System OFF, because it is
// in RAM, so IsTimeSet() is false after one until SetDateTime() runs again. The RTC registers are not a place to keep it, and this port does
// not read a value back from them after a reset. A re-initialisation of the adapter (Deinitialization() and SetParameters()) also starts the
// calendar again, since the counter is cleared.
//
// The clock. The RTC counts the 32.768 kHz low-frequency clock. The adapter starts it with the source of SetClockSource() (the internal RC
// oscillator by default, or the crystal), and only when nothing else has started it, through LowFrequencyClockNRF52::EnsureRunning. The
// high-frequency clock, which System::Init starts for the CPU and the TIMER base, is not touched here. The clock is never stopped, since the
// watchdog and another user may count on it. The RC oscillator is accurate to the datasheet's ppm figure, which is about 21 s a day, so a
// calendar on the RC source drifts. Use the crystal for a calendar that must be right.
//
// The compare channels. Each RTC instance has 3 (RTC0) or 4 (RTC1, RTC2) compare channels (nrf52840_peripherals.h, RTCn_CC_NUM). The last
// channel is the periodic wakeup, and the others are the alarms, so GetAlarmCount() is one less than the channel count (2 on RTC0, 3 on
// RTC1 and RTC2). A compare fires on the 24-bit match only, so a target further away than 2^24 ticks fires early and the interrupt checks the
// full target and arms again. A compare target is armed at least 2 ticks ahead of the counter. That lead is this port's choice: nrfx refuses
// a compare that is within its tick latency (nrfx_rtc.c, the reliable mode of nrfx_rtc_cc_set, lines 163 to 189), and 2 ticks keeps the
// alarm on the second it names.
//
// The backup registers. The RTC has none: GetBackupRegisterCount() is 0, and the write and read return outOfRange.
//
// The interrupts. IrqHandler() serves the overflow and the compare events. The BSP enables RTCn_IRQn, as it does for the TIMER. The alarm and
// the wakeup callbacks are called only for a channel whose interrupt the adapter has enabled.
//
//   RtcAdapterNRF52 rtc(NRF_RTC1);
class RtcAdapterNRF52 : public RtcAdapter<NRF_RTC_Type> {
public:
	// The clock the counter runs on: the internal RC oscillator, or the external 32.768 kHz crystal.
	using ClockSource = LowFrequencyClockNRF52::Source;

	// The most compare channels of any instance.
	static constexpr uint8 maxCompareChannels = 4;


private:
	// An alarm: its definition, and the full tick count of the match it is armed for.
	struct AlarmSlot {
		bool armed = false;
		Alarm alarm;
		uint64 targetTicks = 0;
	};

	// The periodic wakeup: its period, and the full tick count of its next fire.
	struct WakeupSlot {
		bool armed = false;
		uint64 periodTicks = 0;
		uint64 targetTicks = 0;
	};

	// A compare must be armed this many ticks after the counter (see the header).
	static constexpr uint64 compareLeadTicks = 2ULL;


	static uint8 CompareChannelCountOf(const NRF_RTC_Type* rtc) {
		if (rtc == NRF_RTC0) {
			return RTC0_CC_NUM;
		}

		if (rtc == NRF_RTC1) {
			return RTC1_CC_NUM;
		}

		if (rtc == NRF_RTC2) {
			return RTC2_CC_NUM;
		}

		return 0U;
	}


	ClockSource clockSource = ClockSource::Rc;
	uint8 compareChannelCount = 0;
	bool calendarSet = false;
	uint64 calendarEpochSeconds = 0;
	uint64 calendarTicks = 0;
	uint32 overflowCount = 0;
	AlarmSlot alarmSlots[maxCompareChannels];
	WakeupSlot wakeup;


public:
	RtcAdapterNRF52() = default;

	RtcAdapterNRF52(NRF_RTC_Type* rtc, uint32 clockHz = LowFrequencyClockNRF52::lowFrequencyHz) : RtcAdapter(rtc, clockHz), compareChannelCount(CompareChannelCountOf(rtc)) {
	}


	// The clock source that the next start uses. A clock that is already running keeps its source (see LowFrequencyClockNRF52).
	void SetClockSource(ClockSource value) {
		clockSource = value;
	}


	virtual bool IsTimeSet() const override {
		return calendarSet;
	}


	// Sets the calendar to the date and time, and the second starts at 0. The alarms that are armed are moved to the new calendar. The
	// calendar accepts years 2000 to 9999. invalidParameter for a date that does not exist or a year outside that range.
	virtual ResultStatus SetDateTime(const DateTime& dateTime) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (!RtcCalendarNRF52::IsValidDate(dateTime.year, dateTime.month, dateTime.day) ||
			!RtcCalendarNRF52::IsValidTimeOfDay(dateTime.hours, dateTime.minutes, dateTime.seconds)) {
			return ResultStatus::invalidParameter;
		}

		RtcCalendarNRF52::CalendarTime time;
		time.year = dateTime.year;
		time.month = dateTime.month;
		time.day = dateTime.day;
		time.hours = dateTime.hours;
		time.minutes = dateTime.minutes;
		time.seconds = dateTime.seconds;

		System::CriticalSection(true);
		uint64 now = CounterTicks();
		calendarEpochSeconds = RtcCalendarNRF52::SecondsFromEpoch(time);
		calendarTicks = now;
		calendarSet = true;

		for (uint8 index = 0; index < maxCompareChannels && index < GetAlarmCount(); index++) {
			AlarmSlot& slot = alarmSlots[index];
			if (!slot.armed) {
				continue;
			}

			uint64 target = NextAlarmTarget(ToMatchFields(slot.alarm), calendarEpochSeconds, calendarTicks, now);
			if (target != noTarget) {
				slot.targetTicks = target;
				ArmCompare(index, target);
			} else {
				slot.armed = false;
				DisarmCompare(index);
			}
		}
		System::CriticalSection(false);

		return ResultStatus::ok;
	}


	// notReady before SetDateTime(). The fields are the calendar's at the moment of the call.
	virtual Result<DateTime> GetDateTime() const override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (!calendarSet) {
			return ResultStatus::notReady;
		}

		RtcCalendarNRF52::CalendarNow now = RtcCalendarNRF52::NowFromTicks(calendarEpochSeconds, calendarTicks, CounterTicks(), inputClockHz);

		DateTime dateTime;
		dateTime.year = now.time.year;
		dateTime.month = now.time.month;
		dateTime.day = now.time.day;
		dateTime.weekday = CalculateWeekday(now.time.year, now.time.month, now.time.day);
		dateTime.hours = now.time.hours;
		dateTime.minutes = now.time.minutes;
		dateTime.seconds = now.time.seconds;
		dateTime.microseconds = now.microseconds;
		return dateTime;
	}


	// The compare channels, less the one that the wakeup takes.
	virtual uint8 GetAlarmCount() const override {
		if (compareChannelCount == 0U) {
			return 0U;
		}

		return static_cast<uint8>(compareChannelCount - 1U);
	}


	// Arms alarm index. invalidParameter for a field out of its range, outOfRange for an index beyond GetAlarmCount() and notReady before
	// SetDateTime(). outOfRange too for a match that the calendar finds in no month within four years (a day of the month that never comes).
	virtual ResultStatus SetAlarm(uint8 index, const Alarm& alarm) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (index >= GetAlarmCount()) {
			return ResultStatus::outOfRange;
		}

		if (!RtcCalendarNRF52::IsValidTimeOfDay(alarm.time.hours, alarm.time.minutes, alarm.time.seconds)) {
			return ResultStatus::invalidParameter;
		}

		if (alarm.match.day && alarm.match.byWeekday && (alarm.time.weekday < Weekday::Monday || alarm.time.weekday > Weekday::Sunday)) {
			return ResultStatus::invalidParameter;
		}

		if (alarm.match.day && !alarm.match.byWeekday && (alarm.time.day < 1U || alarm.time.day > 31U)) {
			return ResultStatus::invalidParameter;
		}

		if (!calendarSet) {
			return ResultStatus::notReady;
		}

		System::CriticalSection(true);
		uint64 now = CounterTicks();
		uint64 target = NextAlarmTarget(ToMatchFields(alarm), calendarEpochSeconds, calendarTicks, now);
		bool found = target != noTarget;
		if (found) {
			AlarmSlot& slot = alarmSlots[index];
			slot.armed = true;
			slot.alarm = alarm;
			slot.targetTicks = target;
			ArmCompare(index, target);
		}
		System::CriticalSection(false);

		return found ? ResultStatus::ok : ResultStatus::outOfRange;
	}


	virtual ResultStatus DisableAlarm(uint8 index) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (index >= GetAlarmCount()) {
			return ResultStatus::outOfRange;
		}

		alarmSlots[index].armed = false;
		DisarmCompare(index);
		return ResultStatus::ok;
	}


	// Fires onWakeup every periodMs from the moment of the call, on the counter, so it does not need the calendar. The period is rounded up to
	// whole ticks. invalidParameter for 0, and notSupported on an instance with no compare channel. Any other period is made: the counter is
	// followed in software, so the period is not limited by the 24-bit counter. A period missed while the interrupt is held off is skipped.
	virtual ResultStatus SetWakeupTimer(uint32 periodMs) override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (compareChannelCount == 0U) {
			return ResultStatus::notSupported;
		}

		if (periodMs == 0U) {
			return ResultStatus::invalidParameter;
		}

		uint64 periodTicks = ClockMathNRF52::MillisecondsToTicksCeil(periodMs, inputClockHz);
		uint8 index = WakeupIndex();

		System::CriticalSection(true);
		uint64 now = CounterTicks();
		wakeup.armed = true;
		wakeup.periodTicks = periodTicks;
		wakeup.targetTicks = now + periodTicks;
		ArmCompare(index, wakeup.targetTicks);
		System::CriticalSection(false);

		return ResultStatus::ok;
	}


	virtual ResultStatus DisableWakeupTimer() override {
		if (peripheryState != PeripheryState::initialized) {
			return ResultStatus::noInit;
		}

		if (compareChannelCount == 0U) {
			return ResultStatus::notSupported;
		}

		wakeup.armed = false;
		DisarmCompare(WakeupIndex());
		return ResultStatus::ok;
	}


	// The RTC has no backup registers, so the count is 0.
	virtual uint8 GetBackupRegisterCount() const override {
		return 0U;
	}


	virtual ResultStatus WriteBackupRegister(uint8, uint32) override {
		return ResultStatus::outOfRange;
	}


	virtual Result<uint32> ReadBackupRegister(uint8) const override {
		return ResultStatus::outOfRange;
	}


	// Serves the overflow and the compare events. An overflow is counted. A compare whose interrupt is enabled is an alarm, or the wakeup: the
	// full target is checked, because a 24-bit compare can match before its 64-bit target, and then the compare is armed again without a
	// callback. The event is cleared before any callback runs.
	virtual void IrqHandler() override {
		if (rtcHandle->EVENTS_OVRFLW != 0U) {
			rtcHandle->EVENTS_OVRFLW = 0U;
			overflowCount++;
		}

		for (uint8 index = 0; index < compareChannelCount; index++) {
			if (rtcHandle->EVENTS_COMPARE[index] == 0U) {
				continue;
			}

			rtcHandle->EVENTS_COMPARE[index] = 0U;
			uint32 mask = CompareInterruptMask(index);
			if ((rtcHandle->INTENSET & mask) == 0U) {
				continue;
			}

			if (index == WakeupIndex()) {
				ServeWakeup(index);
			} else {
				ServeAlarm(index);
			}
		}
	}


	// Stops the counter, disables the interrupts and clears the events. The calendar and the alarms are lost, as the next start clears the
	// counter. The clock is not stopped.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		rtcHandle->TASKS_STOP = RTC_TASKS_STOP_TASKS_STOP_Trigger;
		rtcHandle->INTENCLR = 0xFFFFFFFFU;
		ClearEvents();

		for (AlarmSlot& slot : alarmSlots) {
			slot.armed = false;
		}
		wakeup.armed = false;
		calendarSet = false;

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


protected:
	// The clock is started if nothing runs it, and the counter starts at its first start with the prescaler 0 and the count cleared. A
	// later SetParameters() while the RTC runs keeps the counter, so the calendar goes on. Only calibrationPpb 0 is accepted: the RTC has no
	// smooth calibration here.
	virtual ResultStatus Initialization() override {
		if (parameters.calibrationPpb != 0) {
			return ResultStatus::invalidParameter;
		}

		if (inputClockHz != LowFrequencyClockNRF52::lowFrequencyHz) {
			return ResultStatus::invalidParameter;
		}

		if (compareChannelCount == 0U) {
			return ResultStatus::invalidParameter;
		}

		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		status = LowFrequencyClockNRF52::EnsureRunning(clockSource);
		if (status != ResultStatus::ok) {
			return status;
		}

		bool firstStart = peripheryState != PeripheryState::initialized;
		if (firstStart) {
			rtcHandle->TASKS_STOP = RTC_TASKS_STOP_TASKS_STOP_Trigger;
			rtcHandle->INTENCLR = 0xFFFFFFFFU;
			ClearEvents();
			rtcHandle->PRESCALER = 0U;
			rtcHandle->TASKS_CLEAR = RTC_TASKS_CLEAR_TASKS_CLEAR_Trigger;
			overflowCount = 0U;
			calendarSet = false;
			for (AlarmSlot& slot : alarmSlots) {
				slot.armed = false;
			}
			wakeup.armed = false;
		}

		rtcHandle->INTENSET = 1U << RTC_INTENSET_OVRFLW_Pos;
		if (firstStart) {
			rtcHandle->TASKS_START = RTC_TASKS_START_TASKS_START_Trigger;
		}

		return AfterInitialization();
	}


private:
	static inline uint32 CompareInterruptMask(uint8 index) {
		return 1U << (RTC_INTENSET_COMPARE0_Pos + index);
	}


	// The compare channel of the wakeup: the last one of the instance.
	uint8 WakeupIndex() const {
		return static_cast<uint8>(compareChannelCount - 1U);
	}


	void ClearEvents() {
		rtcHandle->EVENTS_TICK = 0U;
		rtcHandle->EVENTS_OVRFLW = 0U;
		for (uint8 index = 0; index < maxCompareChannels; index++) {
			rtcHandle->EVENTS_COMPARE[index] = 0U;
		}
	}


	// The full tick count now: the counter is read first and the overflow flag second, with interrupts masked (see ClockMathNRF52::CounterTicks).
	uint64 CounterTicks() const {
		System::CriticalSection(true);
		uint32 counter = rtcHandle->COUNTER & ClockMathNRF52::rtcCounterMask;
		bool pending = rtcHandle->EVENTS_OVRFLW != 0U;
		uint64 wraps = overflowCount;
		System::CriticalSection(false);

		return ClockMathNRF52::CounterTicks(wraps, counter, pending);
	}


	void ArmCompare(uint8 index, uint64 target) {
		rtcHandle->EVENTS_COMPARE[index] = 0U;
		rtcHandle->CC[index] = static_cast<uint32>(target & ClockMathNRF52::rtcCounterMask);
		rtcHandle->INTENSET = CompareInterruptMask(index);
	}


	void DisarmCompare(uint8 index) {
		rtcHandle->INTENCLR = CompareInterruptMask(index);
		rtcHandle->EVENTS_COMPARE[index] = 0U;
	}


	// The match fields of an alarm, with its weekday as the calendar counts it (Monday 1 to Sunday 7).
	static RtcCalendarNRF52::MatchFields ToMatchFields(const Alarm& alarm) {
		RtcCalendarNRF52::MatchFields fields;
		fields.compareSeconds = alarm.match.seconds;
		fields.compareMinutes = alarm.match.minutes;
		fields.compareHours = alarm.match.hours;
		fields.compareDay = alarm.match.day;
		fields.byWeekday = alarm.match.byWeekday;
		fields.seconds = alarm.time.seconds;
		fields.minutes = alarm.time.minutes;
		fields.hours = alarm.time.hours;
		fields.day = alarm.time.day;
		fields.weekday = static_cast<uint8>(alarm.time.weekday);
		return fields;
	}


	// Returned by NextAlarmTarget() when no match is found.
	static constexpr uint64 noTarget = 0xFFFFFFFFFFFFFFFFULL;


	// The first tick count of a match of the fields that is at least the lead ahead of now. The search starts at the second of now, and a
	// target too near the counter moves to the next second. Returns noTarget when no match is found within the calendar's search span.
	uint64 NextAlarmTarget(const RtcCalendarNRF52::MatchFields& fields, uint64 epochAtBase, uint64 ticksAtBase, uint64 nowTicks) const {
		uint64 notBeforeSeconds = epochAtBase + (nowTicks - ticksAtBase) / inputClockHz;
		for (uint32 attempt = 0; attempt < 4U; attempt++) {
			uint64 foundSeconds = 0;
			if (!RtcCalendarNRF52::FindNextMatch(fields, notBeforeSeconds, foundSeconds)) {
				return noTarget;
			}

			uint64 candidate = RtcCalendarNRF52::TicksOfSecond(ticksAtBase, inputClockHz, foundSeconds - epochAtBase);
			if (candidate >= nowTicks + compareLeadTicks) {
				return candidate;
			}

			notBeforeSeconds = foundSeconds + 1U;
		}

		return noTarget;
	}


	// The wakeup fired: the next target is the first period after now, and then the callback.
	void ServeWakeup(uint8 index) {
		uint64 now = CounterTicks();
		if (!wakeup.armed) {
			DisarmCompare(index);
			return;
		}

		if (now < wakeup.targetTicks) {
			ArmCompare(index, wakeup.targetTicks);
			return;
		}

		do {
			wakeup.targetTicks += wakeup.periodTicks;
		} while (wakeup.targetTicks <= now);

		ArmCompare(index, wakeup.targetTicks);
		CallWakeup();
	}


	// An alarm's compare fired. The alarm is called only when its full target has passed, and it is armed for its next match first, so a
	// callback that disables the alarm stays disabled.
	void ServeAlarm(uint8 index) {
		AlarmSlot& slot = alarmSlots[index];
		if (!slot.armed) {
			DisarmCompare(index);
			return;
		}

		uint64 now = CounterTicks();
		if (now < slot.targetTicks) {
			ArmCompare(index, slot.targetTicks);
			return;
		}

		uint64 next = NextAlarmTarget(ToMatchFields(slot.alarm), calendarEpochSeconds, calendarTicks, now);
		if (next != noTarget) {
			slot.targetTicks = next;
			ArmCompare(index, next);
		} else {
			slot.armed = false;
			DisarmCompare(index);
		}

		CallAlarm(index);
	}
};
