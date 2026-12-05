# IWDGAdapterF1

The [IWDG adapter](../../../IWDGAdapter.md) on the STM32F1 independent watchdog.

Header: `#include <Adapter/Port/STM32/F1/IWDGAdapterF1.h>`

Class: `IWDGAdapterF1`. Alias: `AIWDG`. The constructor takes the IWDG instance and the clock of its low-speed oscillator in Hz (default 40000).

The class derives from `IWDGAdapterIwdg` (`Adapter/Port/STM32/Common/IWDGAdapterIwdg.h`), which the F4 adapter also derives from. The register map and the LL functions are the same on both families.

## What the BSP must do

- Nothing for the clock: the IWDG runs from the LSI RC, which the watchdog forces on when it starts (RM0008, section 6 and section 19). The LSI is about 40 kHz, between 30 and 60 kHz (RM0008, section 6). Pass the measured frequency to the constructor if it matters for the deadline.
- Call `SetParameters()` before `Start()`. It unlocks the registers with the write-access key and programs the prescaler and the reload value (RM0008, section 19.4.1 to 19.4.3).

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Unlocks the registers (key 0x5555), writes the prescaler (divider 4) and the reload value (4095). |
| `Start()` | Writes the start key (0xCCCC), waits until the prescaler and reload registers are updated, then reloads. |
| `Reset()` | Writes the reload key (0xAAAA). Call it before the deadline. |

## Not supported

- The prescaler and the reload value are fixed at divider 4 and reload 4095. `minDeadlineMs` is not used, so the deadline is the one the fixed values give (about 0.4 s at 40 kHz).
- The reset-cause flags are not read by this adapter. The window watchdog is a separate peripheral (WWDG) and has no adapter here.
