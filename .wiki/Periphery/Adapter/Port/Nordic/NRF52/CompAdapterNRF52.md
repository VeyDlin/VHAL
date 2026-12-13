# CompAdapterNRF52

The [comparator adapter](../../../CompAdapter.md) on the nRF52840 COMP peripheral: one analog input against a reference, with a result, and events on the crossings.

Header: `#include <Adapter/Port/Nordic/NRF52/CompAdapterNRF52.h>`

Class: `CompAdapterNRF52`. Alias: `AComp`. The adapter has no pins: the input is chosen by analog input number, and the caller sets the pin's direction and disconnects its input buffer.

```cpp
CompAdapterNRF52 comp;
CompAdapterNRF52::Parameters parameters;
parameters.inputPlus = CompAdapterNRF52::inputPlusAin1;
parameters.inputMinus = CompAdapterNRF52::inputMinusInt1V2;
parameters.inputHysteresis = CompAdapterNRF52::hysteresisNone;
parameters.outputBlankingSource = CompAdapterNRF52::OutputBlankingSourceOption{ 0U };
comp.SetParameters(parameters);
bool above = comp.GetOutputLevel();
```

## Options

| Contract | Values |
|----------|--------|
| `InputPlus` | `inputPlusAin0` to `inputPlusAin7` (the `PSEL` field, AnalogInput0 to 7) |
| `InputMinus` | `inputMinusInt1V2` (1.2 V), `inputMinusInt1V8` (1.8 V), `inputMinusInt2V4` (2.4 V), `inputMinusVdd` (VDD), or an external AREF (`EXTREFSEL`, AnalogReference0 to 7) |
| `InputHysteresis` | `hysteresisNone` (no hysteresis), `hysteresis50Mv` (50 mV) |
| `OutputBlankingSource` | Only 0 is accepted; the nRF52840 COMP has no blanking source. |
| `OutputPolarity` | Applied in software: `Inverted` flips `GetOutputLevel()` and the value passed to the interrupt handler. |
| `TriggerMode` | `Interrupt` with `Rising`, `Falling` or both (UP, DOWN, CROSS events). `Event` is not wired. |

The register values are in `nrf52840_bitfields.h`: `PSEL` 2715 to 2722, `REFSEL` 2730 to 2734, `EXTREFSEL` 2742 to 2749, `MODE` 2768 to 2769, `HYST` 2784 to 2785. The reference codes are the adapter's `referenceInt1V2` (0x10) to `referenceVdd` (0x13), so an input code never collides with an AIN code.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Calls `Initialization()` and then `Enable()`. The configuration order is the nRF52 one: reference, external reference, mode, speed, hysteresis, input (`nrfy_comp.h` 100 to 117). |
| `Enable()` | Sets `ENABLE` to enabled, clears `EVENTS_READY`, sends `TASKS_START`, and waits for READY up to 10 ms. |
| `Disable()` | Clears the interrupts, sends `TASKS_STOP`, and disables. |
| `GetOutputLevel()` | Triggers `TASKS_SAMPLE`, then reads `RESULT`: above the reference is true. Inverted when the polarity is inverted. `RESULT` holds the level of the last sample, as nrfx reads it (`nrfy_comp_sample`, `nrfy_comp.h` 183 to 190). |
| `SetInputPlus()`, `SetInputMinus()`, `SetInputHysteresis()` | Each disables the comparator while it writes the field, and enables it again. |
| `SetOutputPolarity()`, `SetTriggerMode()` | `SetTriggerMode()` enables the UP, DOWN and CROSS interrupts that match the flags. |
| `IrqHandler()` | Clears the UP, DOWN and CROSS events, and calls `onInterrupt` with the current output level. The COMP and LPCOMP share `COMP_LPCOMP_IRQn`; LPCOMP is not implemented, so the line is the COMP's alone. |
| `Deinitialization()` | Calls `Disable()`. |

The `SetOutputBlankingSource()` other than 0 returns `invalidParameter`.

## LPCOMP

The nRF52840 has a second comparator, LPCOMP, with the same inputs but a different use: it samples in System ON or System OFF. It is not implemented. The `CompAdapter` contract is a continuous comparison with interrupts on the crossings, and LPCOMP's sampled detection does not give that result without a different mode of operation. The adapter does not cover it; a later change does, with its own contract review.

## Self-test method

The board self-test (`DemoAnalogTest`) checks the comparator by loopback. The probe is AIN1 (P0.03), pulled down and then up by its own pull resistor, with its input buffer disconnected. With the pin at 0 V the output is below the 1.2 V reference; with the pin at VDD it is above. No wire is needed. A GPIO output does not work for this: while the COMP selects the pin, the pin read 0 on the board with its output set to 1, and with the COMP off it followed its pull resistor.

## SoftDevice

The SoftDevice does not use the COMP. The port makes no `sd_*` call for it. The SoftDevice's reserved-peripheral list is checked before the COMP is used with a SoftDevice, and this port does not check it.

## Errata

The nRF52 COMP has no errata check in nrfx: `nrfx_comp.c` contains no `NRF_ERRATA_` test, so the adapter applies none. The configuration order follows `nrfy_comp.h` 100 to 117, and the start and stop follow `nrfx_comp.c` 129, 321 and the STOP writes at 216, 268, 292 and 331.
