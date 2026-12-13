# IwdgAdapterNRF52

The [IWDG adapter](../../../IwdgAdapter.md) on the nRF52840 watchdog timer (WDT). A started watchdog resets the chip when it is not fed before its deadline.

Header: `#include <Adapter/Port/Nordic/NRF52/IwdgAdapterNRF52.h>`

Class: `IwdgAdapterNRF52`. Alias: `AIwdg`. The constructor takes the peripheral:

```cpp
IwdgAdapterNRF52 iwdg(NRF_WDT);
```

## Start cannot be undone

The nRF52840 WDT has one task, TASKS_START, and no stop task (`NRF_WDT_Type` in `nrf52840.h`). Once started, it counts until the reset. `Start()` is therefore not reversible, and `Deinitialization()` returns `notSupported` in every state and changes nothing.

`Initialization()` returns `busy` when the watchdog already runs, so the configuration cannot change after the start.

## Deadline

`Parameters::minDeadlineMs` is converted to ticks of the 32768 Hz clock, rounded up, and written to CRV. The reset therefore comes no earlier than the deadline. CRV is 32 bits, which gives a deadline of about 37 hours at the largest. `GetDeadlineMs()` returns the deadline the counter makes, rounded up.

## Feeding

`Reset()` writes the reload value `0x6E524635` (`WDT_RR_RR_Reload`) to RR[0]. Only RR[0] is enabled (RREN, `WDT_RREN_RR0_Enabled`), so one feed is one register write. The other seven request registers are not used, so one owner feeds the watchdog. A feed before the watchdog starts does nothing.

## Clock

The WDT counts the low-frequency clock. `SetClockSource()` selects the RC oscillator (the default) or the crystal. The clock is started only when it is not running yet, through the helper that the RTC adapter also uses, and it is never stopped.

## Halt and sleep

- `SetPauseWhileHalted(bool)`: CONFIG.HALT. True (the default) pauses the counter while the CPU is halted by the debugger, so a breakpoint does not reset the chip. False keeps it counting.
- `SetPauseWhileSleeping(bool)`: CONFIG.SLEEP. False (the default) keeps the counter running while the CPU sleeps, so a sleep that never ends is reset. True pauses it.

Both are written to CONFIG at `SetParameters()`, before the start.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()`, `Initialization()` | Writes CONFIG, CRV and RREN, and starts the clock first. Returns `invalidParameter` for a deadline of 0 ms and `outOfRange` above the 32-bit tick count. Returns `busy` once the watchdog runs. |
| `Start()` | TASKS_START, then a feed. Does nothing before `SetParameters()` succeeds. |
| `Reset()` | Feeds the watchdog by writing RR[0]. |
| `GetDeadlineMs()` | The deadline the counter makes, in milliseconds, rounded up. |
| `Deinitialization()` | `notSupported`. The watchdog cannot be stopped, and the state is kept. |
| `SetClockSource()`, `SetPauseWhileHalted()`, `SetPauseWhileSleeping()` | Take effect at `SetParameters()`. |

## Reset reason

After a watchdog reset, `POWER->RESETREAS` has the DOG bit set (`POWER_RESETREAS_DOG_Msk`). The field is cumulative, and a bit is cleared by writing 1 to it (`nrf_power.h`, `nrf_power_resetreas_clear`). The board self-test reads the field, reports it, and clears it.

## Errata

The MDK's `nrf52_erratas.h` gives no WDT errata for the nRF52840, and no errata text is in the repository. None is handled here.
