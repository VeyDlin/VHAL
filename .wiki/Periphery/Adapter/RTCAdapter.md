# RTCAdapter

Abstract adapter for the real-time clock: the calendar, the alarms, a periodic wakeup and the backup registers. The calendar, the alarms and the backup registers keep their values while the core sleeps. The BSP selects and starts the clock source, such as the 32.768 kHz crystal or the internal low-speed oscillator. The constructor takes the frequency of that source, and the port sets its prescalers from it.

Header: `#include <Adapter/RTCAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class RTCAdapter : public IAdapter;
```

`HandleType` is the RTC register structure, `RTC_TypeDef` on the STM32 ports. The constructor takes the register structure and the clock frequency: `RTCAdapter(HandleType *rtc, uint32 clockSourceHz)`.

## Types

### Weekday

`Weekday` runs from `Monday = 1` to `Sunday = 7`.

### DateTime

| Field | Range | Description |
|-------|-------|-------------|
| `year` | 2000 to 2099 | Full year. Every port in this tree keeps two digits of the year, or a seconds counter that covers 2000 to 2099 |
| `month` | 1 to 12 | Month |
| `day` | 1 to 31 | Day of the month. Checked against the length of the month |
| `weekday` | `Weekday` | Derived from the date by `SetDateTime()`. Ignored when it is written |
| `hours` | 0 to 23 | Hours |
| `minutes` | 0 to 59 | Minutes |
| `seconds` | 0 to 59 | Seconds |
| `microseconds` | 0 to 999999 | Fraction of the current second. Read only: `SetDateTime()` starts the second at 0 |

### AlarmMatch

`AlarmMatch` says which fields of an alarm must match. A field that is not compared matches every value. Each flag defaults to `true`, except `byWeekday`. `day` compares the day of the month, or the weekday when `byWeekday` is set.

### Alarm

`Alarm` holds `time` (a `DateTime`) and `match` (an `AlarmMatch`).

### Parameters

```cpp
struct Parameters {
    int32 calibrationPpb = 0;
};
```

| Field | Default | Description |
|-------|---------|-------------|
| `calibrationPpb` | `0` | Calibration of the clock source, in parts per billion. A positive value speeds the clock up. Ports without smooth calibration accept only `0` |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Sets the prescalers for the clock source and the calibration. The calendar is not reset. A call pauses the calendar only when a prescaler (on G0 and G4 also the hour format) differs from the value the port holds: a first call whose clock does not fit the reset values, or a call with a clock of another frequency. The pause moves the phase of the 1 Hz tick. A repeated call with the same clock does not pause the calendar, and a new calibration alone does not either. On F1 every call writes the prescaler in configuration mode, because PRL is write only; the counter (RTC_CNT) is not written, and a change of the prescaler reloads the divider (RM0008 18.4.4) |
| `GetParameters()` | `const Parameters&` | The stored parameters |
| `IsTimeSet()` | `bool` | `true` when the calendar has been set since the backup domain lost power |
| `SetDateTime(const DateTime& dateTime)` | `ResultStatus` | Sets the calendar. The weekday is derived from the date |
| `GetDateTime()` | `Result<DateTime>` | Reads the calendar |
| `GetAlarmCount()` | `uint8` | Number of alarms the hardware has |
| `SetAlarm(uint8 index, const Alarm& alarm)` | `ResultStatus` | Arms an alarm. It fires `onAlarm(index)` on every match, until `DisableAlarm()` |
| `DisableAlarm(uint8 index)` | `ResultStatus` | Disarms an alarm |
| `SetWakeupTimer(uint32 periodMs)` | `ResultStatus` | Fires `onWakeup` every `periodMs`, also from the low-power modes that keep the RTC running |
| `DisableWakeupTimer()` | `ResultStatus` | Stops the wakeup timer |
| `GetBackupRegisterCount()` | `uint8` | Number of 32-bit backup registers |
| `WriteBackupRegister(uint8 index, uint32 value)` | `ResultStatus` | Writes a backup register |
| `ReadBackupRegister(uint8 index)` | `Result<uint32>` | Reads a backup register |
| `SetOnAlarm(handler)` | `void` | Replaces `onAlarm`, see [Callbacks](#callbacks) |
| `SetOnWakeup(handler)` | `void` | Replaces `onWakeup` |
| `IrqHandler()` | `void` | Call from each RTC vector the application enables |

The contract also has three static helpers for the calendar. `CalculateWeekday(year, month, day)` returns the `Weekday` of a Gregorian date, by Sakamoto's method. `IsLeapYear(year)` and `DaysInMonth(year, month)` return the leap year rule and the length of a month.

## Statuses

| Operation | Status | Meaning |
|-----------|--------|---------|
| `SetParameters()` | `ok` | The prescalers and the calibration are set |
| | `invalidParameter` | The clock frequency cannot be split into the two prescalers. Or `calibrationPpb` is outside the range the port can reach. F1 accepts only `0` |
| | `notReady` | The clock source is not selected, the RTC clock is off, or the PWR clock is off (F4, G0 and G4). F1 returns `notReady` while no source is selected, or while RTCEN is clear |
| | `timeout` | The prescalers could not be written in initialization mode. On F4 the calendar did not restart after the initialization mode, or the calibration did not take effect. On G0 and G4 the calibration could not be written in time |
| | other | The status of the `beforePeripheryInitialization` hook is returned as it is |
| `SetDateTime()` | `ok` | The calendar is set |
| | `noInit` | The adapter is deinitialized |
| | `invalidParameter` | The date does not exist, the year is outside 2000 to 2099, or the time of day is out of range |
| | `notReady` | The RTC clock or the PWR clock is off |
| | `timeout` | The port could not enter initialization mode. On F4 the calendar also did not restart in time |
| `GetDateTime()` | `ok` | The time and date. `microseconds` is set from the subsecond counter |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The calendar has not been set (`IsTimeSet()` is `false`), or on G0 and G4 the RTC clock is off |
| | `timeout` | F4 only: the shadow registers did not synchronise in time |
| `SetAlarm()` | `ok` | The alarm is armed |
| | `noInit` | The adapter is deinitialized |
| | `outOfRange` | `index` is beyond `GetAlarmCount()` |
| | `invalidParameter` | A time field is out of range. With `byWeekday`, the weekday is not `Monday` to `Sunday`. Without it, the day is not 1 to 31. An alarm has no month, so its day is not checked against the length of a month |
| | `notReady` | The RTC clock or the PWR clock is off |
| | `timeout` | F4, G0 and G4: the alarm registers did not become writable in time |
| | `notSupported` | F1 only: `byWeekday`, or a match that does not compare all of seconds, minutes, hours and day |
| `DisableAlarm()` | `ok` | The alarm is disarmed |
| | `noInit` | The adapter is deinitialized |
| | `outOfRange` | `index` is beyond `GetAlarmCount()` |
| | `notReady` | The RTC clock or the PWR clock is off |
| | `timeout` | F4 only: the alarm registers did not become writable in time. G0 and G4 do not wait, so they never return `timeout` here |
| `SetWakeupTimer()` | `ok` | The wakeup timer is armed |
| | `noInit` | The adapter is deinitialized |
| | `invalidParameter` | `periodMs` is 0, or the port cannot count it. On G0 and G4 a period above 65536 ticks must be a whole number of seconds, and no period can exceed 131072 seconds. On F4 the longest period is 131072 seconds too |
| | `notReady` | The RTC clock or the PWR clock is off |
| | `timeout` | The wakeup counter did not become writable in time |
| | `notSupported` | F1 only: the F1 has no wakeup timer |
| `DisableWakeupTimer()` | `ok` | The wakeup timer is stopped |
| | `noInit` | The adapter is deinitialized |
| | `notReady` | The RTC clock or the PWR clock is off |
| | `timeout` | F4, G0 and G4: the wakeup counter did not become writable in time. The timer is disabled before the wait, so the timeout reports only that the counter did not confirm the change |
| `WriteBackupRegister()` | `ok` | The register is written |
| | `noInit` | The adapter is deinitialized |
| | `outOfRange` | `index` is beyond `GetBackupRegisterCount()` |
| | `notReady` | The PWR clock is off (F4), or the RTC clock is off (G0 and G4). The write is not made |
| | `notSupported` | G0 and G4, when the device has no TAMP block |
| `ReadBackupRegister()` | `ok` | The value is in the `Result` |
| | `noInit` | The adapter is deinitialized |
| | `outOfRange` | `index` is beyond `GetBackupRegisterCount()` |
| | `notReady` | G0 and G4 only, while the RTC clock is off. F4 reads without a clock check |

`IsTimeSet()`, `GetAlarmCount()` and `GetBackupRegisterCount()` have no status. The Get and Read calls and the Set and Write calls of the calendar follow the rules above.

The count of backup registers depends on the port. F4 has 20. G0 has 5. G4 has 16 on G431, G441 and G411, and 32 on the other G4 chips. F1 has 4 on medium-density parts and 20 on high-density parts, and the density is set at build time.

After a successful `Deinitialization()`, `SetDateTime()`, `GetDateTime()`, `SetAlarm()`, `DisableAlarm()`, `SetWakeupTimer()`, `DisableWakeupTimer()`, `WriteBackupRegister()` and `ReadBackupRegister()` return `noInit` until the next successful `SetParameters()`.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onAlarm` | `Callback::Function<void(uint8 alarmIndex)>` | Runs in interrupt context on each match of an armed alarm. `alarmIndex` is the alarm that fired |
| `onWakeup` | `Callback::Function<void()>` | Runs in interrupt context on each wakeup timer period |

The callbacks are `Callback::Function` objects. A stored lambda holds at most two pointers' worth of trivially copyable state. See [IAdapter](IAdapter.md#callbacks).

Replace a callback while its interrupt may run with `SetOnAlarm(handler)` or `SetOnWakeup(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

A port calls `onAlarm` and `onWakeup` only for a source whose interrupt the port has enabled. On F4 the port clears a source's flag whether or not its interrupt is enabled. On G0 and G4 the port reads the masked status, so a disabled source keeps its flag.

A callback runs in interrupt context, so it must only set a flag or post to a queue. The F4 port says that a callback must not call `SetDateTime()`, `SetAlarm()`, `SetWakeupTimer()` or the `Disable...()` methods, because those wait for the RTC to accept writes. The F1 port gives the same rule for `SetDateTime()`, `SetAlarm()` and `DisableAlarm()`.

`IrqHandler()` serves the alarm and the wakeup interrupts. The application calls it from each RTC vector it enables:

- F4: `RTC_Alarm_IRQn` and `RTC_WKUP_IRQn`. The handler checks the flags, so one call per vector is enough.
- G4: `RTC_Alarm_IRQn` (alarms A and B) and `RTC_WKUP_IRQn` (wakeup timer).
- G0: `RTC_TAMP_IRQn`, the only RTC vector of the G0.
- F1: `RTC_IRQn` and `RTC_Alarm_IRQn`.

## BSP Duties

The adapter never selects or starts the clock source, and it never configures the RCC clock tree or the NVIC. The BSP does these:

- Select the RTC clock source in the backup domain control register, and enable it and the RTC clock. The constructor takes the frequency of that source. The port needs a frequency that the two prescalers can express. On F1 the frequency must be 1 Hz to 1048576 Hz.
- Enable the PWR clock, and the RTC bus clock (the APB clock on G0 and G4). On F1 the backup-domain (BKP) clock is needed too. Without these clocks the calls return `notReady`.
- Set the EXTI lines of the RTC as interrupt lines with a rising-edge trigger. They wake the chip from the stop modes. F4 uses EXTI lines 17 (alarms) and 22 (wakeup). G4 uses EXTI lines 17 (alarms) and 20 (wakeup). G0 uses EXTI line 19 for both. F1 uses EXTI line 17 for the alarm. `IrqHandler()` clears the pending bits.
- Enable the RTC vectors in the NVIC, and call `IrqHandler()` from each of them.
- Do not reset the backup domain between calls. A reset of the backup domain clears the calendar, the time marker and the backup registers.

The adapter opens the backup domain (the PWR `DBP` bit) and lifts the RTC write protection around each write, and it restores both afterwards. The application does not need to unlock anything.

## Deinitialization

`Deinitialization()` turns off the alarms, the wakeup timer and their interrupts. It keeps the calendar, the prescalers, the calibration and the backup registers. `LL_RTC_DeInit()` is not called on any port, because it clears the calendar. The clock source and the EXTI and NVIC lines stay with the BSP, in `afterPeripheryDeinitialization`. The destructor calls `Deinitialization()` only for an initialized adapter. Every port runs `BeforeDeinitialization()` first and then its own checks, as the `IAdapter` contract says.

### F4

The before-hook runs first, and a non-`ok` status is returned with nothing changed. The port then calls `DisableAlarm(0)`, `DisableAlarm(1)` and `DisableWakeupTimer()` in that order. Each of them checks the RTC clock source, the RTC clock and the PWR clock, and returns `notReady` before it writes anything. A step that fails returns its status, and the state stays initialized. A step that times out, for example on the wakeup counter, does the same. The state then goes to `deinitialized`, and the after-hook runs.

### G0

The before-hook runs first, as on the other ports. A stopped RTC clock then returns `notReady` before any write. The port then calls `DisableAlarm(0)`, `DisableAlarm(1)` and `DisableWakeupTimer()`. The alarm calls do not wait. The wakeup call waits for the counter, and a timeout there leaves the alarms off and the state initialized. A second call completes the work.

### G4

The before-hook runs first. The port then calls the same three steps as F4. Each disable call checks the RTC clock and returns `notReady` before any write. The alarm calls do not wait, so they never time out. The wakeup call waits for the counter, and a timeout there leaves the state initialized.

### F1

`Deinitialization()` clears `ALRIE` in the RTC control register and the alarm flag. The port enables no other RTC interrupt, so it has no other interrupt to clear. The counter, the prescaler, the alarm value, the time marker and the other backup registers keep their values, and the clock source stays selected. The call returns `notReady` without the PWR and BKP clocks, with nothing changed. It returns `timeout` when a write to the RTC does not complete in time, and a second call is safe. See [RTCAdapterF1](Port/STM32/F1/RTCAdapterF1.md).

## Ports

| Family | Port page | Notes |
|--------|-----------|-------|
| STM32 F1 | [RTCAdapterF1](Port/STM32/F1/RTCAdapterF1.md) | The F1 counter counts seconds, so the port maps the calendar onto it. One alarm, no wakeup timer, no calibration |
| STM32 F4 | No port page yet | RTC v2. Two alarms, a wakeup timer and a smooth calibration of about -487 ppm to +488 ppm. The alarms have a resolution of one second. 20 backup registers |
| STM32 G0 | No port page yet | RTC v3 with TAMP. Two alarms and the wakeup timer share EXTI line 19. 5 backup registers |
| STM32 G4 | No port page yet | RTC v3 with TAMP. Alarms on EXTI line 17, wakeup on EXTI line 20. 16 or 32 backup registers, by chip |
| ESP32, ENS | None in this tree | None |

The contract header names the ESP32 RTC timer and the nRF RTC as targets. No port of them exists in this tree.
