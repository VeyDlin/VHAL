# RTCAdapterF1

STM32F1 port of the RTC adapter: calendar, one alarm, and backup registers, with the F1 seconds counter mapped onto the contract's DateTime.

Header: `#include <Adapter/Port/STM32/F1/RTCAdapterF1.h>`, enabled by `VHAL_STM32_F1_RTC`.

Reference: RM0008 section 18 (RTC; 18.3.3 reading, 18.3.4 configuring, 18.4 registers), section 5.4.1 (PWR_CR, DBP), section 6 (backup registers, 6.4.1 BKP_DRx).

## Calendar Mapping

The F1 RTC is a 32-bit counter of seconds with a 20-bit prescaler. It has no calendar, so the port stores the DateTime as seconds from 2000-01-01 00:00:00 and converts in both directions.

| Range | Result |
|-------|--------|
| 2000-01-01 00:00:00 to 2099-12-31 23:59:59 | The contract range. Counter 0 to 3155759999 |
| Counter past 2099-12-31 23:59:59 | `GetDateTime()` returns `outOfRange` |
| 2136-02-07 06:28:15 | The counter's 32-bit ceiling (counter 4294967295). The counter wraps after it |
| Year outside 2000 to 2099 in `SetDateTime()` or `SetAlarm()` | `invalidParameter` |

The weekday is derived from the date by `CalculateWeekday()`. The sub-second part comes from the divider register (RTC_DIV), which counts down from the prescaler to zero during each second, so the fraction has a resolution of one prescaler tick. RTC_DIV is reloaded by hardware after any change in RTC_PRL or RTC_CNT (RM0008 18.4.4). PRL is write only (RM0008 18.4.3), so the port takes the prescaler from the value it wrote, `inputClockHz - 1`, and never reads it.

## BSP Requirements

- Select the RTC clock in RCC_BDCR (RTCSEL: LSE, LSI or HSE/128) and enable it (RTCEN). The constructor takes that frequency. The prescaler is set from it as frequency minus one, so the frequency must be 1 to 1048576 Hz. `SetParameters()` returns `notReady` while no source is selected or RTCEN is clear.
- Enable the PWR and BKP peripheral clocks. The port returns `notReady` without them. The port sets PWR_CR.DBP around each write to the RTC or the backup registers and restores it afterwards (RM0008 section 5.4.1).
- Do not reset the backup domain between calls. A reset of the backup domain clears the calendar, the time marker and the backup registers.
- For a Stop wakeup, configure EXTI line 17 (RTC alarm) as a rising-edge trigger, unmasked in EXTI_IMR.
- Enable NVIC `RTC_IRQn` (3) and `RTC_Alarm_IRQn` (41). Both vectors call `IrqHandler()`, and the handler checks the flags.

## What Works

| Call | Result |
|------|--------|
| `SetDateTime()` | Writes the counter in configuration mode (CNF), then writes the time marker to DR1. Returns `ok` |
| `IsTimeSet()` | `true` when DR1 holds the marker (0xA5A5). The marker survives a reset while the backup domain has power |
| `GetDateTime()` | Waits for RSF, reads the counter with a retry when its halves change during the read, and derives the date, weekday and microseconds |
| `SetAlarm(0, alarm)` | Writes the alarm counter and sets ALRIE. The alarm fires on an exact match of the counter |
| `DisableAlarm(0)` | Clears ALRIE and the alarm flag |
| `IrqHandler()` | Clears EXTI line 17 and the alarm flag, and calls `onAlarm(0)` only when ALRIE is set |
| `SetParameters()` | Sets the prescaler to the input frequency minus one. Every call enters configuration mode and writes PRL, because PRL is write only (RM0008 18.4.3) and the port cannot read it back to compare. Calibration must be 0 |
| `WriteBackupRegister()` / `ReadBackupRegister()` | 32-bit user registers, see Backup Registers |

## Alarm

- One alarm, index 0. `GetAlarmCount()` returns 1.
- The match is exact on the counter value. The match must compare all of seconds, minutes, hours and day, and `byWeekday` is not possible. A partial match returns `notSupported`.
- The alarm fires once, when the counter reaches the alarm value. A time that is already past never fires.
- The alarm interrupt is on `RTC_IRQn` (ALRIE) and, for Stop, on EXTI line 17.

## Wakeup Timer

The F1 has no wakeup timer. `SetWakeupTimer()` returns `notSupported`. `DisableWakeupTimer()` returns `ok`, because nothing is armed.

## Backup Registers

DR1 holds the time marker, so it is not available to the user. A user register is 32 bits and takes two 16-bit BKP_DR entries, the low half in the lower entry and the high half in the next:

| Density | Entries | `GetBackupRegisterCount()` |
|---------|---------|-----------------------------|
| Medium (STM32F103xB, F101xB, F102xB and F100xB) | DR2 to DR9 | 4 |
| High (STM32F103xE, F103xG, F105xC and F107xC) | DR2 to DR41 | 20 |

The count is set at build time. A build for the high density parts must define `STM32F103xE`, `STM32F103xG`, `STM32F105xC` or `STM32F107xC`; otherwise the count is 4.

## Not Supported

- Wakeup timer (single alarm only).
- Alarm by weekday, or a partial match on the time fields.
- Calibration other than 0. The F1 RTC has no smooth calibration in this port; `SetParameters()` with a non-zero `calibrationPpb` returns `invalidParameter`.
- Dates past 2099-12-31 23:59:59. The contract range ends there.

## Deinitialization

`Deinitialization()` turns the alarm off: it clears ALRIE in RTC_CRH and the alarm flag ALRF. The adapter enables no other RTC interrupt, so there is no second or overflow interrupt to clear. The counter, the prescaler (PRL), the alarm value, the time marker in DR1 and the other backup registers keep their values, and the clock source selected in RCC_BDCR stays. `LL_RTC_DeInit()` (`stm32f1xx_ll_rtc.c`) is not called: it clears the counter and the prescaler, and writes the backup registers, so it would lose the calendar.

The interrupt is cleared in configuration mode (CNF), as the adapter's other writes are. The call returns `notReady` without the PWR and BKP clocks, with nothing changed. An RTOFF that never sets returns `timeout` and leaves the state as it was. If the exit from configuration times out after the interrupt is already off, the call returns `timeout` too; the state stays initialized, and a second call is safe.

`SetDateTime()`, `GetDateTime()`, `SetAlarm()`, `DisableAlarm()`, `SetWakeupTimer()`, `DisableWakeupTimer()`, `WriteBackupRegister()` and `ReadBackupRegister()` return `noInit` until `SetParameters()` brings the RTC back. The destructor calls `Deinitialization()` only for an initialized adapter. The clocks, the backup-domain access and EXTI line 17 stay with the BSP, in `afterPeripheryDeinitialization`.

## Errata

ES096 has no RTC erratum for the medium density parts (STM32F10xx8 and STM32F10xxB). ES0340 Rev 17 and ES022 Rev 11 have no RTC entry either. Two BSP duties from their system sections apply to the clock the RTC runs on:

- LSE startup in harsh environments (ES0340 2.2.6, ES022 2.2.5): the LSE may not start after the first backup-domain power-on in a humid PCB. The board should fit the extra feedback resistor of the erratum (16 to 22 MOhm).
- LSI stabilization time (ES0340 2.2.12, ES022 2.2.9): LSIRDY can be set while the clock is still out of range, so wait 100 us after it before the LSI is used.

## Interrupts

`IrqHandler()` must be called from both `RTC_IRQn` and `RTC_Alarm_IRQn`. The handler does not serve the second and overflow flags, which are not enabled. Callbacks run in interrupt context and must only set a flag or post to a queue. They must not call `SetDateTime()`, `SetAlarm()` or `DisableAlarm()`, because those wait for the RTC to accept writes.
