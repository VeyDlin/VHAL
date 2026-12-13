# RtcAdapterNRF52

The [RTC adapter](../../../RtcAdapter.md) on the nRF52840 RTC peripheral: a 24-bit counter on the low-frequency clock, with a calendar kept in software, alarms, and a periodic wakeup.

Header: `#include <Adapter/Port/Nordic/NRF52/RtcAdapterNRF52.h>`

Class: `RtcAdapterNRF52`. Alias: `ARtc`. The constructor takes the instance and the clock, which is 32768 Hz (the only value accepted):

```cpp
RtcAdapterNRF52 rtc(NRF_RTC1);
```

`NRF_RTC0`, `NRF_RTC1` and `NRF_RTC2` are the instances. RTC0 has 3 compare channels and RTC1 and RTC2 have 4 (`RTC0_CC_NUM`, `RTC1_CC_NUM`, `RTC2_CC_NUM` in `nrf52840_peripherals.h`).

## Ownership

The SoftDevice of the BLE stack uses RTC0, so a BLE image must use RTC1 or RTC2. The adapter does not pick an instance.

## Counter and software count

The counter is 24 bits (COUNTER, 0xFFFFFF) and counts at 32768 Hz with PRESCALER 0. It wraps every 512 seconds. The adapter keeps a 64-bit count in software: the overflow event (EVENTS_OVRFLW) is enabled, and each overflow adds one wrap. The count never needs a reset, and the calendar runs on it.

The prescaler is 0 because the 32768 Hz tick is the finest and the one the alarms need. PRESCALER is written only while the counter is stopped, which is the first start of the adapter.

## Calendar

The calendar is kept in RAM as seconds from 2000-01-01, based on the counter. `SetDateTime()` sets the base at the current counter value, so the calendar starts at the given date and time, with the microseconds at 0. Years from 2000 to 9999 are accepted.

Nothing in the RTC registers survives a reset or a System OFF. The calendar is in RAM, so it is lost at each reset, and `IsTimeSet()` is false until `SetDateTime()` is called again. The RC oscillator drifts by a few hundred parts per million, so the calendar drifts with it.

## Clock source

The low-frequency clock (LFCLK) feeds the RTC. `SetClockSource()` selects the RC oscillator (the default) or the crystal. The clock is started by the first adapter that needs it, through `LowFrequencyClockNRF52::EnsureRunning()`, and only when it is not running yet. It is never stopped, so a second adapter (the watchdog, for example) or a clock user does not stop the clock. The crystal is used only when the board has a 32.768 kHz crystal, which must be selected before the first start.

## Alarms and wakeup

Each alarm is one compare channel, and it fires on every match of its fields until `DisableAlarm()`. The last compare channel is reserved for the wakeup timer, so `GetAlarmCount()` is the number of channels minus one. A match is searched at least two ticks ahead of the counter, so a compare that is already past is moved to the next match.

`SetWakeupTimer(periodMs)` runs a periodic compare on the reserved channel. The period is rounded up to ticks. Missed periods are skipped, so the wakeup callback runs at most once per period.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()`, `Initialization()` | Accepts `calibrationPpb` 0 only (`notSupported` otherwise), and the 32768 Hz clock. Starts the clock, then the counter, and enables the overflow interrupt. |
| `SetDateTime()`, `GetDateTime()`, `IsTimeSet()` | The calendar in RAM, as above. `GetDateTime()` returns `notReady` before `SetDateTime()`. |
| `SetAlarm(index, alarm)`, `DisableAlarm(index)`, `GetAlarmCount()` | `outOfRange` for an index beyond `GetAlarmCount()`. `outOfRange` when no match is found within four years. |
| `SetWakeupTimer(periodMs)`, `DisableWakeupTimer()` | Periodic, on the reserved channel. |
| `GetBackupRegisterCount()`, `WriteBackupRegister()`, `ReadBackupRegister()` | None: the count is 0 and the calls return `outOfRange`. |
| `IrqHandler()` | Counts the overflows, then calls the alarm and wakeup callbacks for the compare events that are enabled. |
| `Deinitialization()` | Stops the counter, clears the interrupts and the events, disarms the alarms and the calendar. The clock is not stopped. |

## Interrupts

The adapter enables its interrupts in the peripheral (INTENSET). The application enables the NVIC line (`RTC1_IRQn`) and calls `IrqHandler()` from `RTC1_IRQHandler`.

## Errata

The MDK's `nrf52_erratas.h` lists the errata numbers, but it gives no text. Errata 132 is the low-frequency clock start delay: the adapter calls `nrf52_errata_132()` and waits for the delay it names before the start. The body of the MDK function returns false for the nRF52840, so no delay is added on this chip. Errata 192 is the low-frequency clock calibration, which the adapter does not use.
