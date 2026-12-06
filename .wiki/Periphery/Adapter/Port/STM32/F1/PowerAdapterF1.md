# PowerAdapterF1

STM32F1 port of [PowerAdapter](../../../../PowerAdapter.md): Sleep, Stop with either regulator, Standby, the WKUP pin, the reset cause, and the PVD. The F1 has one WKUP pin (PA0) and no brown-out flag.

Header: `#include <Adapter/Port/STM32/F1/PowerAdapterF1.h>`, enabled by `VHAL_STM32_F1_POWER`.

Reference: RM0008 section 5 (power control, PWR), section 10.2 (EXTI wakeup lines), section 7.3.10 (RCC_CSR reset flags). Errata: ES096 section 2.2.5 (Standby wakeup sequence).

## BSP Requirements

- Enable the PWR clock (`RCC_APB1ENR` PWREN) before the adapter is used. The adapter does not enable it. Without the clock, the calls that touch PWR (`EnableVoltageMonitor`, `EnableWakeupPin`, `DisableWakeupPin` and `EnterLowPower` except `Sleep`) return `notReady` and write nothing. `Sleep` still works.
- Read `GetResetCause()` and `GetWakeupPin()` first after a start, then call `ClearResetCause()`. The standby flag (`SBF`) and wakeup flag (`WUF`) stay set until `CSBF` and `CWUF` are written.
- Enable `PVD_IRQn` in the NVIC and call `IrqHandler()` from `PVD_IRQHandler()`. The PVD is EXTI line 16.
- Configure PA0 as an input before the WKUP pin is armed.
- For Stop, set up the EXTI line of each wakeup source: EXTI0 for PA0, and EXTI line 17 for the RTC alarm (RM0008 section 10.2). Standby needs no EXTI line.
- Leave the flash interface clock at its reset value in Sleep (ES096 2.2.1).

## What Works

| Call | Result |
|------|--------|
| `EnterLowPower(Sleep)` | Clears SLEEPDEEP, runs `__WFI()`, returns `ok` after the wakeup. Works with the PWR clock off |
| `EnterLowPower(StopMainRegulator)` | Clears LPDS and PDDS, sets SLEEPDEEP, runs `__WFI()`, returns `ok` after the wakeup. Clears the mode bits afterwards |
| `EnterLowPower(StopLowPowerRegulator)` | Sets LPDS, otherwise as Stop with the main regulator |
| `EnterLowPower(Standby)` | Disarms the pin, sets CWUF, re-arms the pin if it was armed (ES096 2.2.5), sets PDDS, runs `__WFI()`. The chip resets on wakeup, so a return means WFI did not enter Standby and `busy` is returned |
| `EnterLowPower` with an EXTI line pending or RTC alarm set | Returns `busy` and writes nothing. Stop is entered only with these bits clear (RM0008 section 5.3.4, Table 14) |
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

## Deinitialization

`Deinitialization()` stops what this adapter started and nothing else. The PVD is switched off (PVDE) and its EXTI line 16 is disabled and cleared, only when `EnableVoltageMonitor()` started it. The WKUP pin is disarmed (EWUP) only when `EnableWakeupPin()` armed it. A PVD or a pin the BSP enabled itself stays on. The voltage level (PLS), the backup-domain bit (DBP) and the clock tree are not written.

`LL_PWR_DeInit()` (`stm32f1xx_ll_pwr.c`) is not called: it resets the whole PWR block through RCC, which would drop the settings above. The call returns `notReady` without the PWR clock, with nothing changed.

`EnterLowPower()`, `EnableWakeupPin()`, `DisableWakeupPin()`, `GetWakeupPin()`, `EnableVoltageMonitor()` and `DisableVoltageMonitor()` return `noInit` until `SetParameters()` brings the adapter back. `GetResetCause()`, `ClearResetCause()` and `IsVoltageLow()` are not refused. The destructor calls `Deinitialization()` only for an initialized adapter. The clock and the PVD's NVIC line stay with the BSP, in `afterPeripheryDeinitialization`.

## Errata

The numbers are those of the table of contents of each sheet. ES0340 Rev 17 is the high-density sheet (STM32F101xC/D/E, F103xC/D/E). ES022 Rev 11 is the connectivity-line sheet (STM32F105xx, F107xx), saved in the reference set as `es0119.txt`. Its footer names it ES022. The ES096 entries are listed in the BSP section above.

- Flash read after WFI (ES0340 2.2.1, ES022 2.2.1): keep FLITFEN set in Sleep. The adapter leaves it at its reset value.
- Debugging Stop with SysTick (ES0340 2.2.3, ES022 2.2.2): with DBG_STOP set, the SysTick interrupt wakes Stop. A debugger session in Stop must disable the SysTick interrupt. The adapter does not touch SysTick.
- Debugging Stop with WFE entry (ES0340 2.2.4, ES022 2.2.3): not reached. The adapter enters Stop and Sleep with WFI only.
- Standby with more than one wakeup source (ES0340 2.2.5, ES022 2.2.4): the adapter does the sequence of the erratum in `EnterLowPower(Standby)`.
- PVD and USB wakeup as events (ES0340 2.2.8): the PVD and USB wakeup lines cannot exit Sleep or Stop when the core waits with WFE. The adapter wakes with WFI and the PVD interrupt, so the erratum does not apply. Do not wait with WFE for the PVD.
- Watchdog flags in Stop (ES0340 2.8.3, ES022 2.7.5): the IWDG RVU and PVU flags are not cleared if Stop is entered at once after a write to the IWDG. The application waits for both flags to clear before it enters Stop. This adapter does not know the watchdog.
- LSI stabilization (ES0340 2.2.12, ES022 2.2.9): 100 us after LSIRDY before the LSI is used, as for the RTC.

## Interrupts

PVD (`PVD_IRQn`) calls `IrqHandler()`, which reports the level through `onVoltageChange`. The callback gets `true` while VDD is below the threshold and `false` when it rises above it.
