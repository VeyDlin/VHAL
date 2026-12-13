# AdcAdapterNRF52

The [ADC adapter](../../../AdcAdapter.md) on the nRF52840 SAADC peripheral: a successive-approximation converter with EasyDMA, blocking reads, 8 channels and 2 internal channels.

Header: `#include <Adapter/Port/Nordic/NRF52/AdcAdapterNRF52.h>`

Class: `AdcAdapterNRF52`. Alias: `AAdc`. The constructor takes the SAADC peripheral (`NRF_SAADC`), and the adapter has no pins: the analog inputs are chosen by channel number.

```cpp
AdcAdapterNRF52 adc;
adc.SetParameters(AdcAdapterNRF52::Parameters{});
adc.SetChannelSettings(1U, AdcAdapterNRF52::ChannelSettings{ AdcAdapterNRF52::Gain::Sixth, AdcAdapterNRF52::Reference::Internal, AdcAdapterNRF52::noNegativeInput });
adc.ConfigRegularGroup(AdcAdapterNRF52::RegularParameters{}, { AdcAdapterNRF52::RegularChannel{ 8U, 10000U } });
uint16 code = 0U;
adc.ReadArray(&code, 1U);
```

## Channels

The channel number is the SAADC input:

| Channel | Input |
|---------|-------|
| 0 to 7 | AIN0 to AIN7 (analog pins, see the datasheet pin table) |
| 8 | VDD |
| 9 | VDDHDIV5 (VDDH divided by five) |

The adapter does not choose pins. The caller sets an AIN pin's direction and input buffer (`PIN_CNF`) before the conversion.

Each rank of the regular group is one SAADC channel slot (rank 1 is `CH[0]`, the first in the scan). `SetChannelSettings(rank, settings)` sets the slot's gain, reference and negative input before `ConfigRegularGroup()`. The gain of the SAADC is not in the contract's `RegularChannel`, so the port keeps it in `ChannelSettings`:

| Gain | Full scale at the input |
|------|-------------------------|
| `Sixth`, `Fifth`, `Quarter`, `Third`, `Half`, `One`, `Two`, `Four` | 1/6 ... 4 (`GAIN` field of `CH[n].CONFIG`) |

The reference is `Internal` (0.6 V) or `Vdd4` (VDD/4). A negative input is `noNegativeInput` for single-ended conversion, or an AIN channel for differential conversion. Differential is refused for VDD and VDDHDIV5.

`SetOversample(level)` sets the oversampling of the group: `Bypass` or 2x to 256x. With oversampling the SAADC converts the burst of samples in hardware and returns their average, and `ReadByteArray()` still returns one result per channel.

## Resolution and results

`Parameters::resolution` is 6, 8, 10, 12, 14 or 16 bits (the `RESOLUTION` register: 8, 10, 12 and 14 bits, and 6 and 16 are refused). A result is signed for a differential channel and unsigned otherwise. `SaadcConversion::MillivoltsFromCode()` (in `Periphery/Adapter/Port/Nordic/NRF52/Helper/SaadcConversion.h`) converts a code to millivolts for a gain and reference, and is covered by a host test.

`Parameters::dataAlignment` must be `Right`. The SAADC has no left alignment, so `Left` returns `notSupported`.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Sets the resolution, then applies the errata 212 workaround when the chip needs it (see Errata). Enables the peripheral after `Initialization()`. |
| `SetChannelSettings(rank, settings)` | Gain, reference and negative input of one rank. Takes effect at the next `ConfigRegularGroup()`. |
| `SetOversample(level)` | Takes effect at the next `ConfigRegularGroup()`. |
| `ConfigRegularGroup()` | Clears the channel slots, then sets each rank. A scan of up to 8 ranks. `scanMode == Disable` needs one rank. |
| `SetRegularChannel()` | Returns the sampling time installed, in nanoseconds: the smallest the SAADC supports at or above `maxSamplingTimeNs`, from 3 us to 40 us. |
| `Calibration()` | Runs the SAADC offset calibration with the timeout of `SetTimeout()`. It needs no channel, as in nrfx (`nrfx_saadc_offset_calibrate`, `nrfx_saadc.c` 827 to 857). |
| `ReadByteArray(buffer, size)` | Blocking. `size` is `2 * ranks`. The buffer must be in RAM and 2-byte aligned. One conversion per call; with oversampling the call returns the average. |
| `Deinitialization()` | Turns the SAADC off. |

## Not supported

| Contract | Reason |
|----------|--------|
| `ReadByteArrayAsync()` | Not implemented; blocking reads only. |
| Injected group (`SetInjectedChannel()`, `InjectedInitialization()`) | The SAADC has no injected group. |
| Watchdog (`AbortWatchDog()`) | The SAADC has per-channel limit comparators (`CH[n].LIMIT`), not a group watchdog. Not wired. |
| `AbortSampling()`, `AbortConfigurationReady()` | No such operations on the SAADC; they do nothing. |
| `AbortRegular()` | Writes `TASKS_STOP`. |
| Common sampling (`CommonSamplingOption`) | The SAADC has one sampling time per channel. |

## SoftDevice

With a SoftDevice running, the port makes no `sd_*` call for the SAADC. The SoftDevice does not expose an API for the SAADC. Check the SoftDevice's reserved-peripheral list before running an SAADC with it: the peripheral must not be in use by the SoftDevice. This port does not check that.

## Errata

| Erratum | Applies to | Effect in this adapter | Citation |
|---------|------------|------------------------|----------|
| 74 | nRF52 (spurious STARTED during calibration) | `WaitForEvent()` waits for `EVENTS_CALIBRATEDONE`, and `ClearEvents()` clears `EVENTS_STARTED` before the calibration. | `nrfx_saadc.c` 1093 to 1100 |
| 212 | chips where `nrf52_errata_212()` holds | `ApplyErrata212()` writes `0x40007FFC` to 0 then 1, and saves and restores the channel configuration and the `0x40007640`, `0x40007644` and `0x40007648` words. | `nrfx_saadc.c` 122 to 146 and 300 to 302; predicate `nrf52_erratas.h` line 10834 |
| 233, 236 | not applied to nRF52840 | `nrfx_saadc.c` applies them only to the 54H, 54L, 71 and 92 families (lines 883 to 886 and 400 to 402). | `nrfx_saadc.c` 400 to 402, 883 to 886 |

The oversampling burst is implicit: `nrfx_saadc.c` 518 to 527 notes that the burst is set by the `BURST` bit of `CH[n].CONFIG` and needs no separate task.

The RAM check of the buffer follows `nrfx_common.h` 187 to 190 (`(addr & 0xE0000000) == 0x20000000`).
