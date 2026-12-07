#pragma once
#include <Adapter/RTCAdapter.h>


// RTC port for STM32F1 (RM0008 section 18). The F1 RTC is a 32-bit seconds counter with a 20-bit prescaler, not a calendar,
// so the port keeps the contract's DateTime as seconds from 2000-01-01 00:00:00. The calendar covers 2000-01-01 00:00:00 to
// 2099-12-31 23:59:59 (the contract's year range); the counter itself runs on to 2136-02-07 06:28:15, and a counter value past
// 2099-12-31 23:59:59 is reported as outOfRange.
//
// BSP must:
//  - Select the RTC clock in RCC_BDCR (RTCSEL: LSE, LSI or HSE/128) and enable it (RTCEN). The constructor takes that
//    source's frequency, which the prescaler is set from (frequency - 1, so it must be 1 to 1048576 Hz). The port returns
//    notReady while no source is selected or RTCEN is clear.
//  - Enable the PWR and BKP peripheral clocks (LL_APB1_GRP1_PERIPH_PWR and LL_APB1_GRP1_PERIPH_BKP). The port returns notReady
//    without them. It sets PWR_CR.DBP around each call that writes the RTC or the backup registers and restores it afterwards
//    (RM0008 section 5.4.1), so the backup domain is not left writable.
//  - Not reset the backup domain between calls, or the calendar, the time marker and the backup registers are lost.
//  - Configure EXTI line 17 (RTC alarm) as a rising-edge trigger, unmasked in EXTI_IMR, for a Stop wakeup. Enable the NVIC
//    RTC_IRQn (3) and RTC_Alarm_IRQn (41); both vectors call IrqHandler(), and the handler checks the flags.
//
// Notes on this port:
//  - One alarm, index 0. The alarm is an exact match on the counter value: the match must compare seconds, minutes, hours
//    and day, and byWeekday is refused with notSupported. A partial match is refused the same way. A time that is already
//    past never fires, because the counter only matches a value once.
//  - No wakeup timer: SetWakeupTimer returns notSupported, DisableWakeupTimer returns ok (nothing is armed).
//  - Calibration is 0 only (RTC_CRL has no smooth calibration on F1); any other value is invalidParameter.
//  - PRL is write only (RM0008 18.4.3), so SetParameters() writes it on every call and the port never reads it back. RTC_DIV is
//    reloaded by hardware after any change in RTC_PRL or RTC_CNT (RM0008 18.4.4).
//  - The sub-second part comes from the divider (RTC_DIV), with a resolution of one prescaler tick.
//  - Backup registers: DR1 holds the time marker that IsTimeSet() reads, so it is not a user register. A user register is
//    32 bits and takes two 16-bit BKP_DR entries, starting at DR2: 4 registers on medium density (DR2 to DR9) and 20 on
//    high density (DR2 to DR41). Only the medium density count is built in; a high density part defines
//    STM32F103xE, STM32F103xG, STM32F105xC or STM32F107xC.
//  - Writes follow the RTOFF and CNF protocol of RM0008 section 18.3.4: the port waits for RTOFF, sets CNF, writes, clears
//    CNF, and waits for RTOFF again.
//  - Reads wait for RSF (RM0008 section 18.3.3), so a read after a reset or a wakeup returns synchronised values.
//  - ES096 has no RTC erratum for the medium density parts.


using ARTC = class RTCAdapterF1;


class RTCAdapterF1: public RTCAdapter<RTC_TypeDef> {
private:
	// The RTC has one alarm (RM0008 section 18.4.6).
	static constexpr uint8 AlarmCount = 1;
	// DR1 holds this marker once SetDateTime() has run, and the backup domain keeps it across resets.
	static constexpr uint8 TimeMarkerRegister = 1;
	static constexpr uint32 TimeMarker = 0xA5A5u;
	// First user backup entry: DR2. Each user register takes two entries.
#if defined(STM32F103xE) || defined(STM32F103xG) || defined(STM32F105xC) || defined(STM32F107xC)
	static constexpr uint8 BackupRegisterCount = 20;
#else
	static constexpr uint8 BackupRegisterCount = 4;
#endif
	static constexpr uint8 FirstUserBackupEntry = 2;
	// Upper bound for a flag or protocol wait. The flags settle within a couple of RTC clock cycles, so this is only a guard
	// against a stopped clock, not a timing budget.
	static constexpr uint32 FlagWaitLoops = 100000;
	// PRL is 20 bits and holds the divider minus one (RM0008 section 18.4.3).
	static constexpr uint32 MaxPrescalerInput = 0x100000;
	static constexpr uint32 PrescalerMask = 0xFFFFFu;
	static constexpr uint32 SecondsPerDay = 86400;
	static constexpr uint32 SecondsPerHour = 3600;
	static constexpr uint32 SecondsPerMinute = 60;
	static constexpr uint16 FirstYear = 2000;
	static constexpr uint16 LastYear = 2099;
	// 2099-12-31 23:59:59 as a counter value: 36525 days from 2000-01-01 to 2100-01-01, less one second.
	static constexpr uint32 LastCounter = 3155759999u;
	static constexpr uint32 MicrosecondsPerSecond = 1000000;


public:
	RTCAdapterF1() = default;
	RTCAdapterF1(RTC_TypeDef *rtc, uint32 clockSourceHz): RTCAdapter(rtc, clockSourceHz) {
	}


	~RTCAdapterF1() {
		if(peripheryState == PeripheryState::initialized) {
			Deinitialization();
		}
	}


	// Turns the alarm off: its interrupt (ALRIE) and its flag. LL_RTC_DeInit is not called, because it clears the counter and
	// the prescaler and writes the backup domain. The counter, the prescaler, the alarm value, the time marker and the backup
	// registers keep their values, and the clock source stays selected. The flag is cleared before the configuration is
	// entered, as WriteAlarm() does, and the interrupt is cleared inside configuration mode, which the adapter's writes use.
	virtual ResultStatus Deinitialization() override {
		ResultStatus status = BeforeDeinitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!IsClockReady()) {
			return ResultStatus::notReady;
		}

		bool wasEnabled = EnableBackupAccess();
		LL_RTC_ClearFlag_ALR(rtcHandle);
		bool disabled = EnterConfiguration();
		if (disabled) {
			LL_RTC_DisableIT_ALR(rtcHandle);
			disabled = LeaveConfiguration();
		}
		RestoreBackupAccess(wasEnabled);

		if (!disabled) {
			return ResultStatus::timeout;
		}

		peripheryState = PeripheryState::deinitialized;
		return AfterDeinitialization();
	}


	// The time marker is written by SetDateTime() and kept in the backup domain, so a set clock reads as set after a reset.
	virtual bool IsTimeSet() const override {
		if (LL_APB1_GRP1_IsEnabledClock(LL_APB1_GRP1_PERIPH_BKP) == 0) {
			return false;
		}

		return (LL_RTC_BKP_GetRegister(BKP, TimeMarkerRegister) & 0xFFFFu) == TimeMarker;
	}


	virtual ResultStatus SetDateTime(const DateTime& dateTime) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsValidDateTime(dateTime)) {
			return ResultStatus::invalidParameter;
		}

		if (!IsClockReady()) {
			return ResultStatus::notReady;
		}

		uint32 counter = ToCounter(dateTime);

		bool wasEnabled = EnableBackupAccess();
		bool written = WriteCounterAndMarker(counter);
		RestoreBackupAccess(wasEnabled);

		return written ? ResultStatus::ok : ResultStatus::timeout;
	}


	// Reads the counter twice around the sub-second divider and retries when the counter changed, so a read never mixes
	// the halves of two counter values. Runs once RSF is set, so the value is synchronised.
	virtual Result<DateTime> GetDateTime() const override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (!IsTimeSet()) {
			return ResultStatus::notReady;
		}

		if (!WaitForSynchronisation()) {
			return ResultStatus::timeout;
		}

		uint32 counter = 0;
		uint32 divider = 0;
		if (!ReadCounterAndDivider(counter, divider)) {
			return ResultStatus::timeout;
		}

		if (counter > LastCounter) {
			return ResultStatus::outOfRange;
		}

		return FromCounter(counter, divider);
	}


	virtual uint8 GetAlarmCount() const override {
		return AlarmCount;
	}


	// Exact match on the counter value. Only a match that compares all of seconds, minutes, hours and day is possible on F1.
	virtual ResultStatus SetAlarm(uint8 index, const Alarm& alarm) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (index >= AlarmCount) {
			return ResultStatus::outOfRange;
		}

		if (!IsExactMatch(alarm.match)) {
			return ResultStatus::notSupported;
		}

		if (!IsValidDateTime(alarm.time)) {
			return ResultStatus::invalidParameter;
		}

		if (!IsClockReady()) {
			return ResultStatus::notReady;
		}

		uint32 counter = ToCounter(alarm.time);

		bool wasEnabled = EnableBackupAccess();
		bool written = WriteAlarm(counter);
		RestoreBackupAccess(wasEnabled);

		return written ? ResultStatus::ok : ResultStatus::timeout;
	}


	virtual ResultStatus DisableAlarm(uint8 index) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (index >= AlarmCount) {
			return ResultStatus::outOfRange;
		}

		if (!IsClockReady()) {
			return ResultStatus::notReady;
		}

		bool wasEnabled = EnableBackupAccess();
		bool disabled = WaitForRtoff();
		if (disabled) {
			LL_RTC_DisableIT_ALR(rtcHandle);
			LL_RTC_ClearFlag_ALR(rtcHandle);
		}
		RestoreBackupAccess(wasEnabled);

		return disabled ? ResultStatus::ok : ResultStatus::timeout;
	}


	// No wakeup timer on F1: the RTC has one alarm and no periodic wakeup.
	virtual ResultStatus SetWakeupTimer(uint32) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::notSupported;
	}


	virtual ResultStatus DisableWakeupTimer() override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		return ResultStatus::ok;
	}


	virtual uint8 GetBackupRegisterCount() const override {
		return BackupRegisterCount;
	}


	// A 32-bit value takes two BKP_DR entries: the low half in the lower entry, the high half in the next one.
	virtual ResultStatus WriteBackupRegister(uint8 index, uint32 value) override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (index >= BackupRegisterCount) {
			return ResultStatus::outOfRange;
		}

		// Without the PWR clock the DBP write is dropped, so the entry would not change while the call reports ok.
		if (!IsBackupWritable()) {
			return ResultStatus::notReady;
		}

		uint8 entry = static_cast<uint8>(FirstUserBackupEntry + index * 2);

		bool wasEnabled = EnableBackupAccess();
		LL_RTC_BKP_SetRegister(BKP, entry, value & 0xFFFFu);
		LL_RTC_BKP_SetRegister(BKP, static_cast<uint32>(entry) + 1U, (value >> 16) & 0xFFFFu);
		RestoreBackupAccess(wasEnabled);

		return ResultStatus::ok;
	}


	virtual Result<uint32> ReadBackupRegister(uint8 index) const override {
		if (peripheryState == PeripheryState::deinitialized) {
			return ResultStatus::noInit;
		}

		if (index >= BackupRegisterCount) {
			return ResultStatus::outOfRange;
		}

		if (LL_APB1_GRP1_IsEnabledClock(LL_APB1_GRP1_PERIPH_BKP) == 0) {
			return ResultStatus::notReady;
		}

		uint8 entry = static_cast<uint8>(FirstUserBackupEntry + index * 2);
		uint32 low = LL_RTC_BKP_GetRegister(BKP, static_cast<uint32>(entry)) & 0xFFFFu;
		uint32 high = LL_RTC_BKP_GetRegister(BKP, static_cast<uint32>(entry) + 1U) & 0xFFFFu;

		return (high << 16) | low;
	}


	// Runs in interrupt context. The callbacks (onAlarm, onWakeup) must only set a flag or post to a queue. They must not
	// call SetDateTime, SetAlarm or DisableAlarm: those wait on RTOFF and CNF, and a thread interrupted in its own write
	// would never finish while this handler runs.
	// The flag is cleared whether or not its interrupt is enabled, so a disarmed alarm does not keep the vector firing. The
	// callback runs only when ALRIE is set.
	virtual void IrqHandler() override {
		LL_EXTI_ClearFlag_0_31(LL_EXTI_LINE_17);

		if (LL_RTC_IsActiveFlag_ALR(rtcHandle) != 0) {
			LL_RTC_ClearFlag_ALR(rtcHandle);

			if (LL_RTC_IsEnabledIT_ALR(rtcHandle) != 0) {
				CallAlarm(0);
			}
		}
	}


protected:
	// Sets the prescaler from the input frequency. The calibration is 0 only.
	virtual ResultStatus Initialization() override {
		ResultStatus status = BeforeInitialization();
		if (status != ResultStatus::ok) {
			return status;
		}

		if (!IsClockReady()) {
			return ResultStatus::notReady;
		}

		if (inputClockHz == 0 || inputClockHz > MaxPrescalerInput) {
			return ResultStatus::invalidParameter;
		}

		if (parameters.calibrationPpb != 0) {
			return ResultStatus::invalidParameter;
		}

		// PRL is write only (RM0008 18.4.3), so the port cannot compare it with the new value. Every call writes it, in
		// configuration mode (RM0008 18.3.4).
		bool wasEnabled = EnableBackupAccess();
		bool written = WritePrescaler(inputClockHz - 1);
		RestoreBackupAccess(wasEnabled);

		if (!written) {
			return ResultStatus::timeout;
		}

		return AfterInitialization();
	}


private:
	static uint32 DaysInYear(uint16 year) {
		return IsLeapYear(year) ? 366U : 365U;
	}


	static bool IsExactMatch(const AlarmMatch& match) {
		return match.seconds && match.minutes && match.hours && match.day && !match.byWeekday;
	}


	static bool IsValidDateTime(const DateTime& dateTime) {
		if (dateTime.year < FirstYear || dateTime.year > LastYear) {
			return false;
		}

		if (dateTime.month < 1 || dateTime.month > 12) {
			return false;
		}

		if (dateTime.day < 1 || dateTime.day > DaysInMonth(dateTime.year, dateTime.month)) {
			return false;
		}

		return dateTime.hours < 24 && dateTime.minutes < 60 && dateTime.seconds < 60;
	}


	// Seconds from 2000-01-01 00:00:00. The date must be valid.
	static uint32 ToCounter(const DateTime& dateTime) {
		uint32 days = 0;
		for (uint16 year = FirstYear; year < dateTime.year; ++year) {
			days += DaysInYear(year);
		}

		for (uint8 month = 1; month < dateTime.month; ++month) {
			days += DaysInMonth(dateTime.year, month);
		}

		days += static_cast<uint32>(dateTime.day - 1);

		return days * SecondsPerDay
			+ static_cast<uint32>(dateTime.hours) * SecondsPerHour
			+ static_cast<uint32>(dateTime.minutes) * SecondsPerMinute
			+ static_cast<uint32>(dateTime.seconds);
	}


	// The inverse of ToCounter(), for a counter value up to LastCounter.
	DateTime FromCounter(uint32 counter, uint32 divider) const {
		uint32 days = counter / SecondsPerDay;
		uint32 rest = counter % SecondsPerDay;

		uint16 year = FirstYear;
		while (days >= DaysInYear(year)) {
			days -= DaysInYear(year);
			year = static_cast<uint16>(year + 1);
		}

		uint8 month = 1;
		while (days >= DaysInMonth(year, month)) {
			days -= DaysInMonth(year, month);
			month = static_cast<uint8>(month + 1);
		}

		DateTime dateTime;
		dateTime.year = year;
		dateTime.month = month;
		dateTime.day = static_cast<uint8>(days + 1);
		dateTime.weekday = CalculateWeekday(year, month, dateTime.day);
		dateTime.hours = static_cast<uint8>(rest / SecondsPerHour);
		dateTime.minutes = static_cast<uint8>((rest % SecondsPerHour) / SecondsPerMinute);
		dateTime.seconds = static_cast<uint8>(rest % SecondsPerMinute);
		dateTime.microseconds = SubSecond(divider);

		return dateTime;
	}


	// The divider counts down from the prescaler to zero during each second (RM0008 section 18.4.4), so the elapsed part of
	// the second is (prescaler - divider) / (prescaler + 1).
	uint32 SubSecond(uint32 divider) const {
		uint64 prescaler = ReadPrescaler();
		if (divider > prescaler) {
			return 0;
		}

		uint64 elapsed = prescaler - divider;
		return static_cast<uint32>((elapsed * MicrosecondsPerSecond) / (prescaler + 1));
	}


	uint32 ReadPrescaler() const {
		uint32 high = rtcHandle->PRLH & 0xFu;
		uint32 low = rtcHandle->PRLL & 0xFFFFu;

		return ((high << 16) | low) & PrescalerMask;
	}


	bool IsClockReady() const {
		if (LL_RCC_GetRTCClockSource() == LL_RCC_RTC_CLKSOURCE_NONE) {
			return false;
		}

		if (LL_RCC_IsEnabledRTC() == 0) {
			return false;
		}

		return IsBackupWritable();
	}


	// The PWR clock is needed for DBP and the BKP clock for the backup entries.
	bool IsBackupWritable() const {
		if (LL_APB1_GRP1_IsEnabledClock(LL_APB1_GRP1_PERIPH_PWR) == 0) {
			return false;
		}

		return LL_APB1_GRP1_IsEnabledClock(LL_APB1_GRP1_PERIPH_BKP) != 0;
	}


	// DBP is set and the previous state is returned, so RestoreBackupAccess() can put it back.
	bool EnableBackupAccess() const {
		bool wasEnabled = (PWR->CR & PWR_CR_DBP) != 0;
		if (!wasEnabled) {
			LL_PWR_EnableBkUpAccess();
		}

		return wasEnabled;
	}


	void RestoreBackupAccess(bool wasEnabled) const {
		if (!wasEnabled) {
			LL_PWR_DisableBkUpAccess();
		}
	}


	// RTOFF is set once the last write has reached the RTC; a write is only accepted then.
	bool WaitForRtoff() const {
		for (uint32 i = 0; i < FlagWaitLoops; ++i) {
			if (LL_RTC_IsActiveFlag_RTOF(rtcHandle) != 0) {
				return true;
			}
		}

		return false;
	}


	// RSF is set by hardware when the registers are synchronised with the APB clock (RM0008 section 18.3.3).
	bool WaitForSynchronisation() const {
		for (uint32 i = 0; i < FlagWaitLoops; ++i) {
			if (LL_RTC_IsActiveFlag_RS(rtcHandle) != 0) {
				return true;
			}
		}

		return false;
	}


	// Configuration mode: LL_RTC_DisableWriteProtection() sets CNF, LL_RTC_EnableWriteProtection() clears it.
	bool EnterConfiguration() {
		if (!WaitForRtoff()) {
			return false;
		}

		LL_RTC_DisableWriteProtection(rtcHandle);
		return true;
	}


	bool LeaveConfiguration() {
		LL_RTC_EnableWriteProtection(rtcHandle);
		return WaitForRtoff();
	}


	bool WritePrescaler(uint32 prescaler) {
		if (!EnterConfiguration()) {
			return false;
		}

		LL_RTC_SetAsynchPrescaler(rtcHandle, prescaler);

		return LeaveConfiguration();
	}


	bool WriteCounterAndMarker(uint32 counter) {
		if (!EnterConfiguration()) {
			return false;
		}

		LL_RTC_TIME_Set(rtcHandle, counter);

		if (!LeaveConfiguration()) {
			return false;
		}

		LL_RTC_BKP_SetRegister(BKP, TimeMarkerRegister, TimeMarker);

		return true;
	}


	bool WriteAlarm(uint32 counter) {
		if (!WaitForRtoff()) {
			return false;
		}

		LL_RTC_ClearFlag_ALR(rtcHandle);

		if (!EnterConfiguration()) {
			return false;
		}

		LL_RTC_ALARM_Set(rtcHandle, counter);

		if (!LeaveConfiguration()) {
			return false;
		}

		LL_RTC_EnableIT_ALR(rtcHandle);

		return true;
	}


	// Reads CNTH, CNTL and CNTH again; the read is taken when the high half did not change, so a carry between the two
	// halves makes the read retry instead of mixing them.
	bool ReadCounter(uint32& counter) const {
		for (uint32 i = 0; i < FlagWaitLoops; ++i) {
			uint32 high = rtcHandle->CNTH & 0xFFFFu;
			uint32 low = rtcHandle->CNTL & 0xFFFFu;
			uint32 highAgain = rtcHandle->CNTH & 0xFFFFu;

			if (high == highAgain) {
				counter = (high << 16) | low;
				return true;
			}
		}

		return false;
	}


	// The counter is read around the divider, and the read is repeated when the counter moved, so the divider belongs to
	// the same second as the counter.
	bool ReadCounterAndDivider(uint32& counter, uint32& divider) const {
		for (uint32 i = 0; i < FlagWaitLoops; ++i) {
			uint32 first = 0;
			uint32 second = 0;
			if (!ReadCounter(first)) {
				return false;
			}

			divider = LL_RTC_GetDivider(rtcHandle) & PrescalerMask;

			if (!ReadCounter(second)) {
				return false;
			}

			if (first == second) {
				counter = first;
				return true;
			}
		}

		return false;
	}
};
