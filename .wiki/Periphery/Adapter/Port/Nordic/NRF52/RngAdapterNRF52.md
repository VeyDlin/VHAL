# RngAdapterNRF52

The [RNG adapter](../../../RngAdapter.md) on the nRF52840 random number generator. It returns 32-bit words, four bytes from the hardware, polled through EVENTS_VALRDY.

Header: `#include <Adapter/Port/Nordic/NRF52/RngAdapterNRF52.h>`

Class: `RngAdapterNRF52`. Alias: `ARng`. The constructor takes the peripheral:

```cpp
RngAdapterNRF52 rng(NRF_RNG);
```

## Bias correction

CONFIG.DERCEN (`RNG_CONFIG_DERCEN`) turns on the von Neumann corrector, which removes the bias of the raw bits at the cost of rate. It is on by default. nrfx also turns it on by default (`nrfx_rng.h`, the default configuration with `error_correction = true`, and `nrfx_rng.c`, which calls `nrf_rng_error_correction_enable` when the flag is set). `SetErrorCorrection(false)` turns it off, for a test of the raw source. The setting takes effect at `SetParameters()`.

## Rate

The datasheet rate of the nRF52840 is not in this repository, and the MDK gives none. The adapter makes no claim of its own. The board self-test measures the rate of a 64 KB fill and prints it in Mbit/s.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()`, `Initialization()` | Stops the generator, sets DERCEN, starts it, and checks one byte within `Parameters::timeoutMs`. Returns `timeout` when no byte comes in time. |
| `Read()` | One 32-bit word from four VALRDY events. The first byte is the low byte. Returns `timeout` when a byte does not come in time, and `noInit` before `SetParameters()` succeeds. |
| `Fill(span)` | The common fill of the interface, built on `Read()`. |
| `Deinitialization()` | Stops the generator. The next `SetParameters()` starts it again. |

The generator is not stopped between reads. The VALRDY shortcut to STOP is off (nrfx does the same, `nrfx_rng.c`, which disables `NRF_RNG_SHORT_VALRDY_STOP_MASK`), so the generator runs until `Deinitialization()`.

## Errors

`invalidData` is never returned. The MDK gives the RNG no error flag for a failed source, so a source that stops producing bytes shows as `timeout`.

## Interrupts

The adapter polls and does not enable the RNG interrupt.

## Errata

The MDK's `nrf52_erratas.h` gives no RNG errata for the nRF52840, and no errata text is in the repository. None is handled here.
