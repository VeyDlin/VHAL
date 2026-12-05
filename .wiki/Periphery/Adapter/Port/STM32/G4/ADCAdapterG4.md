# ADCAdapterG4

The [ADC adapter](../../../ADCAdapter.md) on the STM32G4 ADC instances. The adapter is `ADCAdapter<ADC_TypeDef>` with no DMA handle type, so this port has no DMA path. `ReadByteArrayAsync()` runs on the end-of-conversion and overrun interrupts.

Header: `#include <Adapter/Port/STM32/G4/ADCAdapterG4.h>`

Alias: `AADC`. The constructor takes the ADC instance: `AADC adc1 = { ADC1 };`.

Enabled by `#define VHAL_STM32_G4_ADC`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port.

## Injected group

`ConfigInjectedGroup(parameters, group)` sets the trigger and the continuous mode, then the channels. `ConfigInjectedGroup(list)` keeps the default parameters, a software trigger and a single conversion. A group takes up to 4 channels; a fifth is refused with `invalidParameter`.

The channels are written to JSQR in order (RM0440 section 21.7.16): rank 1 is JSQ1, and the length is JL, the group length minus one. The result of the first channel is in JDR1. The sampling time of each channel goes to SMPR when the channel is set.

- `StartInjected()`: with a software trigger it sets JADSTART; with an external trigger it arms the trigger by setting the rising edge in JEXTEN. It enables the end-of-sequence interrupt, so `onInterrupt(Irq::Injected, 0)` runs when the group ends. The interrupt is disabled after the end in single mode, and `AbortInjected()` disables it in any mode. It returns `noInit` before a group is configured.
- `ReadInjected(rank)`: returns the JDR of the rank, 1 to 4, as `Result<uint16>`. Any other rank is `invalidParameter`.
- `ReadInjectedGroup(out)`: enables the ADC if needed, starts the group, waits for its end with the adapter timeout, then copies the result of each rank into `out`. `out` shorter than the group is `invalidParameter`, and the wait ends with `timeout`.

The external trigger uses the injected JEXTSEL codes of RM0440 Table 167 (ADC1/2), which are not the regular codes of `TriggerSource`. Pass the injected code as the `TriggerSourceOption` value.

## Analog Watchdog

`SetWatchdog(WatchdogParameters)` has three watchdogs, numbered 1 to 3 (RM0440, section 21.4.28). `DisableWatchdog(number)` turns one off, and `AbortWatchDog()` turns all three off.

- Watchdog 1 compares 12-bit data and guards one channel (`CFGR` `AWD1CH`, with `AWD1SGL` set) or all regular channels (`AWD1SGL` cleared). Its thresholds are `TR1`: HT in bits 27:16 and LT in bits 11:0.
- Watchdogs 2 and 3 compare 8-bit data (RM0440 Table 173). Their thresholds are `TR2` and `TR3`: HT in bits 23:16 and LT in bits 7:0, so both are at most `0xFF`. They take a bit per channel in `AWD2CR` and `AWD3CR`; all channels set the mask of the 19 channels (bits 18:0).
- At 6, 8 or 10-bit resolution the comparison of watchdog 1 is on the left-aligned 12-bit data, so the low 12 minus the resolution bits of each threshold must be zero. A threshold that is not exact is refused, never rounded.

`SetWatchdog()` writes the thresholds and the channel selection, clears the watchdog's flag, and enables the watchdog and its interrupt. The interrupt calls `onInterrupt(Irq::Watchdog, number)`.

The default `high` of `WatchdogParameters` is `0xFFFF`, which is above both limits, so it is refused on every watchdog. Set `high` explicitly.

## Sampling Interrupt

`SetSamplingEvent(true)` sets EOSMPIE, the end-of-sampling interrupt enable (RM0440 section 21.4.23). The flag is set at the end of each regular sampling phase, and the interrupt calls `onInterrupt(Irq::Sampling, 0)` and clears the flag. `SetSamplingEvent(false)` clears the enable. `AbortSampling()` clears the enable and the flag.

## Refused

| Call | Result |
|------|--------|
| `SetInjectedChannel()` with a rank outside 1 to 4 | `invalidParameter` |
| `SetWatchdog()` with a number outside 1 to 3, or a `low` above `high` | `invalidParameter` |
| `SetWatchdog()` with a threshold above 12 bits on watchdog 1, or above 8 bits on watchdogs 2 and 3 | `invalidParameter` |
| `SetWatchdog()` with a watchdog 1 threshold whose low bits are not zero at the resolution | `invalidParameter` |
| `SetWatchdog()` with a channel above 18 unless `allChannels` | `invalidParameter` |
| `DisableWatchdog()` with a number outside 1 to 3 | `invalidParameter` |

A DMA is not attached on this port, so there is no DMA check to run.
