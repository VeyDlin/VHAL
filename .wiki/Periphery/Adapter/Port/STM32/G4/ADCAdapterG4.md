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

## Refused

| Call | Result |
|------|--------|
| `SetInjectedChannel()` with a rank outside 1 to 4 | `invalidParameter` |

A DMA is not attached on this port, so there is no DMA check to run.
