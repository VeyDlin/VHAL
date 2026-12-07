# ADCAdapterG0

The [ADC adapter](../../../ADCAdapter.md) on the STM32G0 ADC1. With `#define VHAL_STM32_G0_DMA` the adapter is `ADCAdapter<ADC_TypeDef, ADMA>`, so the DMA is the `DMAAdapterG0` attached with `SetDMA()`. Without that define the adapter is `ADCAdapter<ADC_TypeDef>`: it has no `SetDMA()` and no DMA code, and the reads still clear the ADC's DMA request bits, as before.

Header: `#include <Adapter/Port/STM32/G0/ADCAdapterG0.h>`

Alias: `AADC`. The constructor takes the ADC instance: `AADC adc1 = { ADC1 };`.

Enabled by `#define VHAL_STM32_G0_ADC`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port.

## Regular Trigger

With an external regular trigger the adapter sets the rising edge in EXTEN when the group is configured. The read then sets ADSTART, which arms the trigger, and the conversion starts at the next edge (RM0444 section 15.3.12). A software trigger sets no edge and the read starts the conversion at once.

## Ending a Read

A regular group runs while ADSTART is set. In single mode with a software trigger the hardware clears ADSTART at the end of the sequence. With a hardware trigger, or in continuous mode, ADSTART stays set, so the group goes on converting until ADSTP stops it (RM0444 sections 15.3.12 and 15.3.14).

| Read end or abort | Stop | Wait |
|-------------------|------|------|
| Synchronous read, after its last conversion | ADSTP, if ADSTART is still set | bounded by the timeout; a stop that does not finish returns `timeout` |
| Synchronous read, a conversion that does not come in time (for example a hardware trigger that never came) | ADSTP, if ADSTART is still set | bounded by the timeout; the read returns `timeout` either way, and the group is not left armed |
| Interrupt read, its last conversion (single mode) | ADSTP, if ADSTART is still set | none: the interrupt only sets ADSTP |
| Normal (one-shot) DMA, transfer complete | ADSTP, if ADSTART is still set | none |
| Circular DMA, transfer complete | none: the group keeps running | none |
| Continuous interrupt read, each buffer filled | none: the group keeps running | none |
| `AbortRegular()`, and `AbortAll()` through it | ADSTP, if a group runs | bounded by the timeout; ignored when it expires, as the call returns nothing |

A read that starts first waits, bounded by the timeout, until ADSTART and ADSTP are both clear. A stop that a read end left pending is waited for and not issued again. A group that is still running is stopped and waited for before the new read sets ADSTART (RM0444 section 15.3.14). The same wait stands before a restricted write, such as `WriteConfigurationRegisterBits()` or a watchdog window. The interrupts never wait, because the millisecond tick may not advance in an interrupt.

With a software trigger, an interrupt read that finds its group still running after its last conversion calls `onError(Error::AdcConfig)`. With a hardware trigger that is expected, since ADSTART stays set, and no error is reported.

An overrun calls `onError(Error::Overrun)` and does not end the read: the conversion goes on, and the read stays busy until `AbortRegular()`.

`AbortWatchDog()` does not change the state of the regular read. A one-rank read stays `busy` while its group runs on.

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
- `AbortRegular()`, which clears them (it returns nothing, so a timeout of that wait is not reported). `AbortRegular()` stops a running group first (see [Ending a Read](#ending-a-read)), then ends the read and sets the state to `ready`;
- watchdog 1 in `SetWatchdog()` and `DisableWatchdog(1)`, which return the status. These resume a group that the write stopped: the ADC is enabled, then ADSTART is set again, the state stays `busy`, and the counters and the buffer position are not reset. The conversions during the gap are lost. The write costs a stop, a disable and an enable while the ADC is on. If the write fails after the group was stopped, the group is not running, so the state becomes `ready` and the read is abandoned.
- watchdogs 2 and 3 in `SetWatchdog()` and `DisableWatchdog()`, for the channel masks `AWD2CR` and `AWD3CR`. RM0444 sections 15.12.13 and 15.12.14 allow those registers to be written only while `ADEN` is cleared, so they go through the same stop, disable, write and enable, and a running group is started again in the same way.
The watchdog writes of `SetWatchdog()`, `DisableWatchdog()` and `AbortWatchDog()` (`CFGR1`, `AWD2CR`, `AWD3CR` and the interrupt enables in `IER`) do not use this helper. They use one stop window, described in [Analog Watchdog](#analog-watchdog).

A DMA that was running is not stopped by the helper, and `AbortRegular()` is the call that stops it.

## Refused

| Call | Result |
|------|--------|
| `ReadByteArrayAsync()` with a DMA whose request, direction or width does not match | `invalidParameter` |
| 6 or 8-bit resolution with left alignment and a DMA attached | `invalidParameter` |
| `ReadByteArrayAsync()` with a DMA whose address mode is not `FixedToIncrementing`, or on a pointer that is not ADC1 | `invalidParameter` |
| A `CFGR1` wait (stop, disable) that runs out, from a DMA start, a read, `SetWatchdog()` or `DisableWatchdog()` | `timeout`, with the bits unchanged |
| `SetWatchdog()` or `DisableWatchdog()` that changes a restricted bit while a regular group of more than one rank runs | `busy`, nothing written |
| `ReadByteArrayAsync()` while a read runs | `busy` |
| `ConfigRegularGroup()` while a regular conversion runs (ADSTART set), after a wait for a stop that a read left pending | `busy`, nothing written, the stored parameters unchanged, and the group is not stopped. `AbortRegular()` stops it first: CHSELR and SMPR need ADSTART = 0 (RM0444 sections 15.12.10 and 15.12.6) |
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

`SetWatchdog()` writes the threshold (`AWDxTR`), the watchdog's channel selection and enable, clears the watchdog's flag, and enables its interrupt. The threshold has no write condition (section 15.7.4), so it is written with no stop, during a conversion too. The channel selection and enable are restricted: `CFGR1` for watchdog 1, and `AWD2CR` and `AWD3CR` for watchdogs 2 and 3, are written only while `ADEN` is cleared (sections 15.12.4, 15.12.13 and 15.12.14). The interrupt enable is restricted too: it is written only while `ADSTART` is cleared (section 15.12.2). These bits go in one stop window, which is opened only when one of them changes.

- No restricted bit changes: no window. The threshold, the flag and the enable are written with no stop, so a continuous read keeps running.
- A regular group of one rank is running: the group is stopped (`ADSTP`, then `ADSTART` is cleared, section 15.3.14). If a `CFGR1`, `AWD2CR` or `AWD3CR` bit changes, the ADC is also disabled (`ADDIS`, section 15.3.4) and enabled again with the stabilization delay. The bits are written, and the group is started again once. One conversion is lost. The state stays `busy`, and the counters and the buffer position are kept. A change of the interrupt enable alone stops the group and does not disable the ADC.
- A regular group of more than one rank is running: the call returns `busy` and writes nothing, the threshold included. A stop resets the scan sequence, so restarting the ADC would begin a new sequence (section 15.3.14), and the data would be misaligned after the restart.
- A stop or a disable that runs out returns `timeout`, and nothing is written. If the regular group was stopped, the state becomes `ready`.

Each call opens at most one window, so `SetWatchdog()` and `DisableWatchdog()` cost at most one stop and one restart of the regular group. `DisableWatchdog(n)` uses the same window. `AbortWatchDog()` uses one window for all three watchdogs, and returns nothing: a refused or timed-out window leaves the watchdogs enabled, and it does not change the state, which belongs to the regular read. The interrupt calls `onInterrupt(Irq::Watchdog, number)`, so the callback knows which watchdog fired. `AbortWatchDog()` turns the watchdogs and their interrupts off, and leaves the overrun interrupt as it is.

The default `high` of `WatchdogParameters` is `FullScale`, the top of the range at the current resolution, so the default parameters are accepted on each watchdog.

## Sampling Interrupt

`SetSamplingEvent(true)` sets EOSMPIE, the end-of-sampling interrupt enable (RM0444 section 15.4.4). The flag is set at the end of each sampling phase, and the interrupt calls `onInterrupt(Irq::Sampling, 0)` and clears the flag. `SetSamplingEvent(false)` clears the enable. `AbortSampling()` clears the enable and the flag.

## Completion and Errors

The DMA completion calls `onInterrupt(Irq::Conversion)`. A DMA error calls `onError` with `Error::Overrun`. The overrun interrupt is enabled in DMA mode too, so an overrun of the conversions calls `onError` with `Error::Overrun` as well.

## Deinitialization

`Deinitialization()` ends the transfers and the interrupts (`AbortAll()`, which also stops the DMA this adapter drives), then calls `LL_ADC_DeInit()`. The G0 ADC has one instance and that call touches only its own registers: it disables the ADC, waits for the stop, and resets the instance's interrupt enables, flags, configuration and calibration. The common registers (prescaler, temperature sensor and VREFINT enables) and the clock stay as they are. The `noInit` and destructor rules are the same as on the other ports.
