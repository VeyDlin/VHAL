# IWDGAdapterF1

The [IWDG adapter](../../../IWDGAdapter.md) on the STM32F1 independent watchdog.

Header: `#include <Adapter/Port/STM32/F1/IWDGAdapterF1.h>`

Class: `IWDGAdapterF1`. Alias: `AIWDG`. The constructor takes the IWDG instance and the clock of its low-speed oscillator in Hz (default 40000).

The class is a standalone adapter: it has its own copy of the code, and the F4 adapter has its own copy too (the families are kept apart on purpose). The register map and the LL functions are the same on both families, but each copy is edited on its own.

## What the BSP must do

- Nothing for the clock in the code: the IWDG runs from the LSI RC (RM0008, section 19). The LSI is about 40 kHz, between 30 and 60 kHz (RM0008, section 7.2). Starting the watchdog forces the LSI on, and it cannot be disabled after that (RM0008 section 7.2.9, "Watchdog clock"; section 8.2.9 on the connectivity line), so the adapter does not switch it on. Pass the measured frequency to the constructor if it matters for the deadline.
- Call `SetParameters()` before `Start()`. It unlocks the registers with the write-access key and programs the prescaler and the reload value (RM0008, section 19.4.1 to 19.4.3).

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Unlocks the registers (key 0x5555), then picks the smallest divider (4 x 2^PR, PR 0 to 6) whose table maximum reaches `minDeadlineMs`, and the smallest reload value (RL) that reaches it. A minimum above the largest timeout (26214 ms at 40 kHz) returns `invalidParameter` and writes nothing. |
| `Start()` | Writes the start key (0xCCCC), waits until the prescaler and reload registers are updated, then reloads. |
| `Reset()` | Writes the reload key (0xAAAA). Call it before the deadline. |

## Not supported

- The timeout is `4 x 2^PR x (RL + 1) / f` (RM0008, section 19.4 and Table 96). `GetDeadlineMs()` returns it rounded up to whole milliseconds, so it is never below the minimum. At 40 kHz, a 1000 ms minimum gives PR 2 and RL 2499, a 1 ms minimum gives PR 0 and RL 9.
- The clock is the one the constructor is given. The LSI varies (30 to 60 kHz, RM0008 section 7.2), so the timeout does too unless the LSI is calibrated.
- The reset-cause flags are not read by this adapter. The window watchdog is a separate peripheral (WWDG) and has no adapter here.

## Deinitialization

`Deinitialization()` returns `notSupported`. The independent watchdog cannot be stopped once it is started, so the call calls no hook and leaves the state as it is. The watchdog keeps running, and `Reset()` and `SetParameters()` keep working.

## Errata

The numbers are those of each sheet's table of contents: ES096 Rev 15 (medium density, the reference set), ES0340 Rev 17 (high density) and ES022 Rev 11 (connectivity line, saved as `es0119.txt`).

- RVU and PVU not cleared at a low APB clock (ES096 2.7.1 and 2.7.2, ES0340 2.8.1 and 2.8.2, ES022 2.7.1 and 2.7.2): a write to the reload or prescaler register sets RVU or PVU, and the hardware clears the flag only when the APB clock is more than twice the IWDG clock. Below that, the flag stays set and the next write to the register never completes. `Start()` polls `LL_IWDG_IsReady()`, which reads the status register, without a bound, so at a low APB clock it does not return. The BSP must keep the APB clock above twice the IWDG clock (above 80 kHz for a 40 kHz LSI). The adapter is given the IWDG clock, not the APB clock, so it cannot check this.
- RVU and PVU not cleared in Stop (ES096 2.7.3, ES0340 2.8.3, ES022 2.7.5): if Stop is entered right after a write to the watchdog, the flags stay set. The application waits until both flags are clear before it enters Stop (see `PowerAdapterF1.md`).
