# ADCAdapterG0

The [ADC adapter](../../../ADCAdapter.md) on the STM32G0 ADC1. The adapter is `ADCAdapter<ADC_TypeDef, ADMA>`, so the DMA is the `DMAAdapterG0` attached with `SetDMA()`.

Header: `#include <Adapter/Port/STM32/G0/ADCAdapterG0.h>`

Alias: `AADC`. The constructor takes the ADC instance: `AADC adc1 = { ADC1 };`.

Enabled by `#define VHAL_STM32_G0_ADC`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port.

## Regular Trigger

With an external regular trigger the adapter sets the rising edge in EXTEN when the group is configured. The read then sets ADSTART, which arms the trigger, and the conversion starts at the next edge (RM0444 section 15.3.12). A software trigger sets no edge and the read starts the conversion at once.

## Asynchronous Read by DMA

`ReadByteArrayAsync(uint8* buffer, uint16 size)` with a DMA attached moves the conversions by DMA. The buffer holds one item per sample:

- 6 and 8-bit resolution: one byte per sample.
- 10 and 12-bit resolution: one halfword per sample.

The count given to the DMA is `size` bytes, rounded down to whole samples. The DMA divides it by its own item width, which the check below has fixed to the resolution, so a 6 or 8-bit conversion fills one byte per sample and never overruns the buffer.

Before it starts the DMA, the adapter checks it with `CheckPeripheral()`:

| Check | Required value |
|-------|----------------|
| Request | `Adc1` |
| Direction | `PeripheralToMemory` |
| Peripheral width | One item per sample: 8 bits at 6 and 8-bit resolution, 16 bits at 10 and 12-bit resolution |
| Memory width | The same width as the peripheral |

On a mismatch the read returns `invalidParameter` and the ADC state goes back to `ready`.

6 and 8-bit resolution with left alignment is refused with `invalidParameter`: a byte read of the left-aligned register takes the wrong bits.

The adapter does not set the DMAMUX request or the widths. The application configures the DMA with `SetParameters()`.

## Refused

| Call | Result |
|------|--------|
| `ReadByteArrayAsync()` with a DMA whose request, direction or width does not match | `invalidParameter` |
| 6 or 8-bit resolution with left alignment and a DMA attached | `invalidParameter` |
| `ReadByteArrayAsync()` while a read runs | `busy` |
| `InjectedInitialization()`, `SetInjectedChannel()` | `notSupported` |
| `SetWatchdog()` with a number outside 1 to 3, or a channel above 18 unless `allChannels` | `invalidParameter` |
| `SetWatchdog()` with `low` above `high`, or a `high` above the top of the range at the resolution | `invalidParameter` |
| `DisableWatchdog()` with a number outside 1 to 3 | `invalidParameter` |

The G0 ADC has no injected group in hardware: RM0444 Rev 6, section 15, lists only the regular sequencer. So `notSupported` is the hardware limit, not a missing port.

## Analog Watchdog

`SetWatchdog(WatchdogParameters)` has three watchdogs, numbered 1 to 3 (RM0444 Rev 6, section 15.7). `DisableWatchdog(number)` turns one off, and `AbortWatchDog()` turns all three off.

- Watchdog 1 guards one channel (`CFGR1` `AWD1CH`, with `AWD1SGL` set) or all regular channels (`AWD1SGL` cleared).
- Watchdogs 2 and 3 take a bit per channel in `AWD2CR` and `AWD3CR`: one channel sets one bit, all channels set the mask of the 19 channels (bits 18:0).
- The thresholds are 12 bits: `high` goes to HT in bits 27:16 and `low` to LT in bits 11:0 of `AWDxTR`.
- The thresholds are in result units at the current resolution, right aligned as `Read` returns them: at 8 bits the range is 0 to 255. Every G0 watchdog compares the left-aligned 12-bit data (RM0444 Table 77 and section 15.7.2), so the register takes the value shifted left by 12 minus the resolution bits. No value is rounded or refused for its low bits.

`SetWatchdog()` writes the thresholds and the channel selection, clears the watchdog's flag, and enables the watchdog and its interrupt. The interrupt calls `onInterrupt(Irq::Watchdog, number)`, so the callback knows which watchdog fired. `AbortWatchDog()` turns the watchdogs and their interrupts off, and leaves the overrun interrupt as it is.

The default `high` of `WatchdogParameters` is `FullScale`, the top of the range at the current resolution, so the default parameters are accepted on each watchdog.

## Sampling Interrupt

`SetSamplingEvent(true)` sets EOSMPIE, the end-of-sampling interrupt enable (RM0444 section 15.4.4). The flag is set at the end of each sampling phase, and the interrupt calls `onInterrupt(Irq::Sampling, 0)` and clears the flag. `SetSamplingEvent(false)` clears the enable. `AbortSampling()` clears the enable and the flag.

## Completion and Errors

The DMA completion calls `onInterrupt(Irq::Conversion)`. A DMA error calls `onError` with `Error::Overrun`. The overrun interrupt is enabled in DMA mode too, so an overrun of the conversions calls `onError` with `Error::Overrun` as well.

## Deinitialization

`Deinitialization()` ends the transfers and the interrupts (`AbortAll()`, which also stops the DMA this adapter drives), then calls `LL_ADC_DeInit()`. The G0 ADC has one instance and that call touches only its own registers: it disables the ADC, waits for the stop, and resets the instance's interrupt enables, flags, configuration and calibration. The common registers (prescaler, temperature sensor and VREFINT enables) and the clock stay as they are. The `noInit` and destructor rules are the same as on the other ports.
