# PowerAdapterF1

STM32F1 port of [PowerAdapter](../../../../PowerAdapter.md): Sleep, Stop with either regulator, Standby, the WKUP pin, the reset cause, and the PVD. The F1 has one WKUP pin (PA0) and no brown-out flag.

Header: `#include <Adapter/Port/STM32/F1/PowerAdapterF1.h>`, enabled by `VHAL_STM32_F1_POWER`.

Reference: RM0008 section 5 (power control, PWR), section 5.3.7 (EXTI wakeup lines), section 7.3.15 (RCC_CSR reset flags). Errata: ES096 section 2.2.5 (Standby wakeup sequence).

## BSP Requirements

- Enable the PWR clock (`RCC_APB1ENR` PWREN) before the adapter is used. The adapter does not enable it. Without the clock, the calls that touch PWR (`EnableVoltageMonitor`, `EnableWakeupPin`, `DisableWakeupPin` and `EnterLowPower` except `Sleep`) return `notReady` and write nothing. `Sleep` still works.
- Read `GetResetCause()` and `GetWakeupPin()` first after a start, then call `ClearResetCause()`. The standby flag (`SBF`) and wakeup flag (`WUF`) stay set until `CSBF` and `CWUF` are written.
- Enable `PVD_IRQn` in the NVIC and call `IrqHandler()` from `PVD_IRQHandler()`. The PVD is EXTI line 16.
- Configure PA0 as an input before the WKUP pin is armed.
- For Stop, set up the EXTI line of each wakeup source: EXTI0 for PA0, and EXTI line 17 for the RTC alarm (RM0008 section 5.3.7). Standby needs no EXTI line.
- Leave the flash interface clock at its reset value in Sleep (ES096 2.2.1).

## What Works

| Call | Result |
|------|--------|
| `EnterLowPower(Sleep)` | Clears SLEEPDEEP, runs `__WFI()`, returns `ok` after the wakeup. Works with the PWR clock off |
| `EnterLowPower(StopMainRegulator)` | Clears LPDS and PDDS, sets SLEEPDEEP, runs `__WFI()`, returns `ok` after the wakeup. Clears the mode bits afterwards |
| `EnterLowPower(StopLowPowerRegulator)` | Sets LPDS, otherwise as Stop with the main regulator |
| `EnterLowPower(Standby)` | Disarms the pin, sets CWUF, re-arms the pin if it was armed (ES096 2.2.5), sets PDDS, runs `__WFI()`. The chip resets on wakeup, so a return means WFI did not enter Standby and `busy` is returned |
| `EnterLowPower` with an EXTI line pending or RTC alarm set | Returns `busy` and writes nothing. The hardware ignores a Stop request in that state (RM0008 Table 14) |
| `EnableWakeupPin(WKUP1, Rising)` | Sets EWUP. Only the rising edge exists on the F1 |
| `EnableWakeupPin(_, Falling)` | `notSupported` |
| `DisableWakeupPin(WKUP1)` | Clears EWUP |
| `EnableVoltageMonitor(level)` | Sets PLS to the level, arms EXTI line 16 for both edges, then sets PVDE |
| `DisableVoltageMonitor()` | Clears PVDE and disarms EXTI line 16 |
| `IsVoltageLow()` | Reads PVDO while PVDE is set |
| `IrqHandler()` | Clears the EXTI line 16 pending bit, then calls `onVoltageChange(low)` |
| `GetResetCause()` | Order: LPWRRSTF, WWDGRSTF, IWDGRSTF, SFTRSTF, SBF (`LowPowerWakeup`), PORRSTF, PINRSTF |
| `ClearResetCause()` | Sets RMVF in RCC_CSR. Sets CSBF and CWUF when the PWR clock is on |
| `GetWakeupPin()` | `WKUP1` only for a standby wakeup by the pin: SBF and WUF set, EWUP set, and the RTC alarm flag clear. Otherwise `notAvailable` |

## Voltage Levels

PLS field of PWR_CR, RM0008 section 5.4.1:

| Threshold | PLS |
|-----------|-----|
| `V2_2` | 000 |
| `V2_3` | 001 |
| `V2_4` | 010 |
| `V2_5` | 011 |
| `V2_6` | 100 |
| `V2_7` | 101 |
| `V2_8` | 110 |
| `V2_9` | 111 |

## Not Supported

- Falling-edge wakeup on the WKUP pin.
- Any WKUP pin other than PA0. The F1 has one.
- A brown-out flag. A brown-out reset sets PORRSTF, so it reads as `PowerOn`.
- Stop with a wakeup source on an EXTI line the BSP has not set up. The hardware does not wake on it.

## Interrupts

PVD (`PVD_IRQn`) calls `IrqHandler()`, which reports the level through `onVoltageChange`. The callback gets `true` while VDD is below the threshold and `false` when it rises above it.
