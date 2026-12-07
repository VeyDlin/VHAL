# ADCAdapterG0

The [ADC adapter](../../../ADCAdapter.md) on the STM32G0 ADC1. With `#define VHAL_STM32_G0_DMA` the adapter is `ADCAdapter<ADC_TypeDef, ADMA>`, so the DMA is the `DMAAdapterG0` attached with `SetDMA()`. Without that define the adapter is `ADCAdapter<ADC_TypeDef>`: it has no `SetDMA()` and no DMA code, and the reads still clear the ADC's DMA request bits, as before.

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
| Address mode | `FixedToIncrementing`: the data register address is fixed and the buffer increments (RM0444 section 15.5.5) |

The G0 has one ADC, and its DMAMUX request is ADC1 (RM0444 section 11.3, Table 55). A pointer that is not ADC1 is refused the same way.

On a mismatch the read returns `invalidParameter` and the ADC state goes back to `ready`. The check runs before the ADC is touched, so a refused start enables nothing and writes no request bit.

6 and 8-bit resolution with left alignment is refused with `invalidParameter`: a byte read of the left-aligned register takes the wrong bits.

The adapter does not set the DMAMUX request or the widths. The application configures the DMA with `SetParameters()`.

## Request Mode

The DMA's circular mode sets the ADC's DMA request mode, not the ADC's continuous mode (RM0444 section 15.5.5):

- a normal DMA takes one shot: `DMACFG` is 0, which is `LL_ADC_REG_DMA_TRANSFER_LIMITED`, and `DMAEN` is 1. The ADC stops the requests at the last transfer of the DMA, and the data register is frozen once that transfer completes.
- a circular DMA takes the circular request: `DMACFG` and `DMAEN` are 1, which is `LL_ADC_REG_DMA_TRANSFER_UNLIMITED`.

A read that is not a DMA read clears both bits before it starts. The synchronous read and the interrupt read therefore start with `DMAEN` and `DMACFG` cleared, so that a read after a completed one-shot DMA gets a new conversion, not the frozen data register (section 15.5.5). These reads do not restore the bits afterwards.

## Writing CFGR1

`CFGR1` holds the DMA request bits and the watchdog 1 bits (`AWD1EN`, `AWD1SGL`, `AWD1CH`). RM0444 section 15.12.4 allows the software to program `CFGR1` only while `ADEN` is cleared. The adapter writes these bits through one private helper, which does the following:

- If the bits already have the wanted value, it writes nothing.
- If the ADC is disabled, it writes the bits.
- If the ADC is enabled, it stops a running regular group (`ADSTP`, then it waits until `ADSTART` is cleared, section 15.3.14), disables the ADC (`ADDIS`, then it waits until `ADEN` is cleared, section 15.3.4), writes the bits, and enables the ADC again with the stabilization delay the port uses.
- The helper reports whether it stopped a running group, and it does not change the state.
- Each wait is bounded by the port timeout. If a wait runs out, the helper returns `timeout` and the bits are not written.

The helper is used by:

- the DMA start, with the request mode above;
- the synchronous read and the interrupt read, which clear `DMAEN` and `DMACFG`. A read starts its own conversion, so it resumes nothing;
- `AbortRegular()`, which clears them (it returns nothing, so a timeout of that wait is not reported). `AbortRegular()` ends the read and sets the state to `ready`;
- watchdog 1 in `SetWatchdog()` and `DisableWatchdog(1)`, which return the status. These resume a group that the write stopped: the ADC is enabled, then ADSTART is set again, the state stays `busy`, and the counters and the buffer position are not reset. The conversions during the gap are lost. The write costs a stop, a disable and an enable while the ADC is on. If the write fails after the group was stopped, the group is not running, so the state becomes `ready` and the read is abandoned.
- watchdogs 2 and 3 in `SetWatchdog()` and `DisableWatchdog()`, for the channel masks `AWD2CR` and `AWD3CR`. RM0444 sections 15.12.13 and 15.12.14 allow those registers to be written only while `ADEN` is cleared, so they go through the same stop, disable, write and enable, and a running group is started again in the same way.
- the interrupt enables of watchdogs 1 to 3 (`IER`), which RM0444 section 15.12.2 allows to be written only while `ADSTART` is cleared. A running group is stopped (`ADSTP`), the bit is written, and the group is started again with `ADSTART`, without a disable of the ADC. A stop that runs out returns `timeout` and leaves the bit unchanged, and the read is abandoned (state `ready`).

A DMA that was running is not stopped by the helper, and `AbortRegular()` is the call that stops it.

## Refused

| Call | Result |
|------|--------|
| `ReadByteArrayAsync()` with a DMA whose request, direction or width does not match | `invalidParameter` |
| 6 or 8-bit resolution with left alignment and a DMA attached | `invalidParameter` |
| `ReadByteArrayAsync()` with a DMA whose address mode is not `FixedToIncrementing`, or on a pointer that is not ADC1 | `invalidParameter` |
| A `CFGR1` wait (stop, disable) that runs out, from a DMA start, a read, `SetWatchdog()` or `DisableWatchdog()` | `timeout`, with the bits unchanged |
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

`SetWatchdog()` writes the thresholds, clears the watchdog's flag, and enables the watchdog and its interrupt. For watchdog 1 the channel selection and the enable are `CFGR1` bits, so they go through the helper in [Writing CFGR1](#writing-cfgr1). On an enabled ADC the write costs a stop, a disable and an enable, and a regular group that was running is started again afterwards with ADSTART. A continuous acquisition therefore keeps running, with its state and buffer position kept; the conversions during the gap are lost. The call returns `timeout` if a wait runs out. `DisableWatchdog(1)` clears the same bits the same way, and clears the channel selection with the enable. Watchdogs 2 and 3 take their channel masks in `AWD2CR` and `AWD3CR`, which are written with the ADC disabled (section 15.12.13 and 15.12.14), so a watchdog write during a running conversion stops the group, writes, and restarts it, and the conversions in the gap are lost. The thresholds have no write condition (section 15.7.4) and are written directly. The interrupt calls `onInterrupt(Irq::Watchdog, number)`, so the callback knows which watchdog fired. `AbortWatchDog()` turns the watchdogs and their interrupts off, and leaves the overrun interrupt as it is.

The default `high` of `WatchdogParameters` is `FullScale`, the top of the range at the current resolution, so the default parameters are accepted on each watchdog.

## Sampling Interrupt

`SetSamplingEvent(true)` sets EOSMPIE, the end-of-sampling interrupt enable (RM0444 section 15.4.4). The flag is set at the end of each sampling phase, and the interrupt calls `onInterrupt(Irq::Sampling, 0)` and clears the flag. `SetSamplingEvent(false)` clears the enable. `AbortSampling()` clears the enable and the flag.

## Completion and Errors

The DMA completion calls `onInterrupt(Irq::Conversion)`. A DMA error calls `onError` with `Error::Overrun`. The overrun interrupt is enabled in DMA mode too, so an overrun of the conversions calls `onError` with `Error::Overrun` as well.

## Deinitialization

`Deinitialization()` ends the transfers and the interrupts (`AbortAll()`, which also stops the DMA this adapter drives), then calls `LL_ADC_DeInit()`. The G0 ADC has one instance and that call touches only its own registers: it disables the ADC, waits for the stop, and resets the instance's interrupt enables, flags, configuration and calibration. The common registers (prescaler, temperature sensor and VREFINT enables) and the clock stay as they are. The `noInit` and destructor rules are the same as on the other ports.
