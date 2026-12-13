# PowerAdapterNRF52

The [power adapter](../../../PowerAdapter.md) on the nRF52840 POWER peripheral: the reset reason, the power-fail comparator, the sleep and System OFF. The clock is not in this adapter: `System::InitPlatform` starts the HFXO, and the LFCLK is not used here.

Header: `#include <Adapter/Port/Nordic/NRF52/PowerAdapterNRF52.h>`

Class: `PowerAdapterNRF52`. Alias: `APower`. The constructor takes no arguments; the peripheral is `NRF_POWER`.

## Modes

| Mode | nRF52840 | Behaviour |
|------|----------|-----------|
| `Sleep` | System ON | `EnterLowPower()` runs `__WFI()` and returns after the wakeup of any enabled interrupt. |
| `Stop` | not on the chip | Returns `invalidParameter`. The nRF52840 has no mode between System ON and System OFF. |
| `Shutdown` | System OFF | Writes `SYSTEMOFF = Enter`, waits for the write to complete (`__DSB()`), and loops on `__WFE()` (`nrf_power.h` 1408 to 1417). The RAM is lost, and the chip resets on the wakeup, so `EnterLowPower()` does not return. |

## Reset cause

`GetResetCause()` reads `RESETREAS` (`nrf_power.h` 804 to 827). The flags are cumulative, so the most specific one wins:

| Flag | Reset cause |
|------|-------------|
| OFF, LPCOMP, NFC, VBUS | `LowPowerWakeup` |
| DOG | `IndependentWatchdog` |
| SREQ | `Software` |
| RESETPIN | `Pin` |
| LOCKUP, DIF | `Unknown` (the enum has no cause for them) |
| none set | `PowerOn` |

A brown-out is not separated from a power-on: with no flag set, `nrf_power.h` 806 to 809 says the cause is either, so the port reports `PowerOn`. `ClearResetCause()` writes the read value back, which clears the set flags (a field is cleared by writing 1, `nrf_power.h` 817 to 827). Read the cause before clearing it.

## Voltage monitor

`EnableVoltageMonitor(threshold)` sets `POFCON`: the threshold field from 1.7 V to 2.8 V in 0.1 V steps (`threshold1V7` to `threshold2V8`, `nrf52840_bitfields.h` 8952 to 8995), and the enable bit. The POFWARN event fires when the supply falls below the threshold, and the interrupt is enabled with `INTENSET`.

Departures from the contract:

- The nRF52840 has no event for the supply rising again. `onVoltageChange` is called with `low = true` only, and `IsVoltageLow()` stays true until `DisableVoltageMonitor()`.
- POFWARN shares `POWER_CLOCK_IRQn` with the USB supply events (USBDETECTED, USBPWRRDY, USBREMOVED). The application's `POWER_CLOCK_IRQHandler` calls this adapter's `IrqHandler()` and the USB adapter's handler, and each clears only its own events. `IrqHandler()` clears POFWARN only.

## Wakeup pins

The nRF52840 has no dedicated wakeup inputs. A GPIO wakes the chip from System OFF when its `PIN_CNF[n].SENSE` is met. `EnableWakeupPin(pin, edge)` configures the pin as an input with the input buffer connected and no pull, with `SENSE` set to High for `Rising` and Low for `Falling`.

Departure: the contract's edge is a LEVEL here. The chip wakes while the pin holds the level, not on the transition. A caller that wants an edge waits for the pin to leave the level before entering System OFF.

`GetWakeupPin()` returns the first pin with `SENSE` set whose `LATCH` bit is set, and only after a System OFF wakeup (LowPowerWakeup). It returns `notAvailable` otherwise.

## What does not exist on nRF52840

| Contract item | Result |
|---------------|--------|
| Stop mode (`StopMainRegulator`, `StopLowPowerRegulator`) | Not on the chip: `invalidParameter`. |
| `LowPowerFault` and `OptionLoad` reset causes | No such reset on the nRF52840: they are not reported. |
| WKUP1 to WKUP3 wakeup pins | Not on the chip; a wakeup pin is a GPIO with SENSE. |
| Edge-triggered wakeup | Level only (see Wakeup pins). |
| Brown-out reset cause | Not distinguished from a power-on (see Reset cause). |

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Empty `Parameters`. Calls `Initialization()`: the POFWARN interrupt is off and the monitor is disabled. |
| `EnterLowPower()` | `Sleep` (WFI) and `Shutdown` (System OFF). `Stop` is refused. |
| `GetResetCause()`, `ClearResetCause()` | As above. |
| `EnableWakeupPin()`, `DisableWakeupPin()`, `GetWakeupPin()` | As above. |
| `EnableVoltageMonitor()`, `DisableVoltageMonitor()`, `IsVoltageLow()`, `IrqHandler()` | As above. |
| `Deinitialization()` | Disables the voltage monitor. |

## SoftDevice

With a SoftDevice enabled, the SoftDevice owns the POWER and CLOCK peripherals and their interrupt. The calls of the port are replaced by these `sd_*` calls from the SoftDevice API reference (not in the local sources, so check them against the SoftDevice version used):

- `sd_power_reset_reason_get()` and `sd_power_reset_reason_clr()` replace the `RESETREAS` read and clear.
- `sd_power_system_off()` replaces the `SYSTEMOFF` write. It does not return.
- `sd_power_pof_enable()` and `sd_power_pof_threshold_set()` replace the `POFCON` writes; the SoftDevice reports the POF event through its event handler.
- `sd_power_mode_set()` and `sd_power_dcdc_mode_set()` set the power mode, which this port does not change.

Direct writes to `POFCON`, `RESETREAS` and `SYSTEMOFF` while a SoftDevice runs are not allowed by the SoftDevice, and this port does not check it. The `sd_*` paths are not implemented here.

## Errata

nrfx has no errata check for the POWER events, POFCON or the reset reason in `nrfx_power.c`, so the adapter applies none. The POF handling follows `nrfx_power.c` 172 to 205.
