# ADCAdapterG4

The [ADC adapter](../../../ADCAdapter.md) on the STM32G4 ADC instances. With `#define VHAL_STM32_G4_DMA` the adapter is `ADCAdapter<ADC_TypeDef, ADMA>`, so a DMA can serve the regular group. Without that define it is `ADCAdapter<ADC_TypeDef>`: it has no `SetDMA()` and no DMA code, and the reads still clear the ADC's DMA request bits. `ReadByteArrayAsync()` runs on the end-of-conversion and overrun interrupts, or on the DMA's transfer complete when a DMA is set. The DMA path is described in the [G4 paragraph of the ADC adapter page](../../../ADCAdapter.md).

Header: `#include <Adapter/Port/STM32/G4/ADCAdapterG4.h>`

Alias: `AADC`. The constructor takes the ADC instance: `AADC adc1 = { ADC1 };`.

Enabled by `#define VHAL_STM32_G4_ADC`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port.

## Injected group

`ConfigInjectedGroup(parameters, group)` sets the trigger and the continuous mode, then the channels. `ConfigInjectedGroup(list)` keeps the default parameters, a software trigger and a single conversion. A group takes up to 4 channels; a fifth is refused with `invalidParameter`.

The channels are written to JSQR in order (RM0440 section 21.7.16): rank 1 is JSQ1, and the length is JL, the group length minus one. The result of the first channel is in JDR1. The sampling time of each channel goes to SMPR when the channel is set.

- `StartInjected()`: it sets JADSTART for either source. With an external trigger the rising edge is set in JEXTEN first, and the hardware trigger takes effect once JADSTART is set (RM0440 section 21.4.15). A hardware trigger while JADSTART is clear is ignored. It enables the end-of-sequence interrupt, so `onInterrupt(Irq::Injected, 0)` runs when the group ends. The interrupt is disabled after the end in single mode, and `AbortInjected()` disables it in any mode. It returns `noInit` before a group is configured.
- `ReadInjected(rank)`: returns the JDR of the rank, 1 to 4, as `Result<uint16>`. Any other rank is `invalidParameter`.
- `ReadInjectedGroup(out)`: enables the ADC if needed, starts the group, waits for its end with the adapter timeout, then copies the result of each rank into `out`. `out` shorter than the group is `invalidParameter`, and the wait ends with `timeout`.

The external trigger uses the injected JEXTSEL codes of RM0440 Table 167 (ADC1/2), which are not the regular codes of `TriggerSource`. Pass the injected code as the `TriggerSourceOption` value.

## Analog Watchdog

`SetWatchdog(WatchdogParameters)` has three watchdogs, numbered 1 to 3 (RM0440, section 21.4.28). `DisableWatchdog(number)` turns one off, and `AbortWatchDog()` turns all three off.

- Watchdog 1 compares the left-aligned 12-bit data and guards
- Watchdogs 2 and 3 compare DATA[11:4] (RM0440 Table 174), so their thresholds are 8-bit values, and a result of `n` bits has its low `n - 8` bits dropped.
- The thresholds are in result units at the current resolution, right aligned as `Read` returns them. Watchdog 1 takes the value shifted left by 12 minus the resolution bits, so nothing is rounded. Watchdogs 2 and 3 need `low` to be a multiple of 2 to the power `n - 8`, and `high` to be one less than such a multiple or `FullScale`; otherwise the call is `invalidParameter`.

`SetWatchdog()` writes the thresholds (`TR1` to `TR3`), the watchdog's channel selection and enable, clears the watchdog's flag, and enables its interrupt. The interrupt calls `onInterrupt(Irq::Watchdog, number)`. `AbortWatchDog()` turns the watchdogs and their interrupts off, and leaves the overrun interrupt as it is.

The thresholds can be written during a conversion. RM0440 section 21.4.10 allows `ADC_TRy` to change while a conversion runs, and the note of section 21.4.28 applies the new values from the next conversion, with the watchdog masked for the one conversion in between. The field notes of sections 21.7.8 to 21.7.10 say `ADSTART` and `JADSTART` must be cleared; the port follows 21.4.10 and 21.4.28, so `TR1` to `TR3` are written with no stop.

The other watchdog fields are restricted. `AWD1EN` needs `ADSTART` cleared (section 21.7.4), `AWD1SGL` and `AWD1CH` need `ADSTART` and `JADSTART` cleared (section 21.7.4), `AWD2CR` and `AWD3CR` need both cleared (sections 21.7.19 and 21.7.20), and the watchdog interrupt enables need both cleared (section 21.7.2). These bits go in one stop window, which is opened only when one of them changes. The window stops each group that runs, once: the regular group (`ADSTP`, section 21.4.17) and the injected group (`JADSTP`). It writes the bits, then starts each group it stopped again (section 21.4.15). A continuous read keeps its state and its buffer position.

- A regular group of more than one rank that is running is refused: the call returns `busy`, and nothing is written. A stop resets the scan sequence, so relaunching the ADC restarts a new sequence (section 21.4.17), and the data would be misaligned after the restart.
- A regular group of one rank is stopped, and its one conversion in the gap is lost.
- A stop that does not finish returns `timeout`, and nothing is written. A regular stop that does not finish abandons the read (state `ready`). An injected stop that does not finish, after the regular group was stopped by the same call, starts the regular group again, so the read goes on.

`SetWatchdog()` and `DisableWatchdog()` cost at most one stop and one start of each group. `AbortWatchDog()` uses one window for all three watchdogs. It returns nothing, so a refused or timed-out window leaves the watchdogs enabled. It does not change the state: that belongs to the regular read.

The DMA request bits `DMACFG` and `DMAEN` need `ADSTART` and `JADSTART` cleared (section 21.7.4). A request change stops a running injected group and starts it again, and stops a running regular group without starting it again, because the read that asked for the request starts its own conversion.

The field notes of sections 21.7.8 to 21.7.10 require the stop for the thresholds, but section 21.4.28 says they may change during a conversion. The adapter follows the field notes.

The default `high` of `WatchdogParameters` is `FullScale`, the top of the range at the current resolution, so the default parameters are accepted on every watchdog.

## Sampling Interrupt

`SetSamplingEvent(true)` sets EOSMPIE, the end-of-sampling interrupt enable (RM0440 section 21.4.23). The flag is set at the end of each regular sampling phase, and the interrupt calls `onInterrupt(Irq::Sampling, 0)` and clears the flag. `SetSamplingEvent(false)` clears the enable. `AbortSampling()` clears the enable and the flag.

## Regular trigger

With an external regular trigger the adapter sets the rising edge in EXTEN when the group is configured. The read then sets ADSTART, which arms the trigger, and the conversion starts at the next edge (RM0440 section 21.4.15). A software trigger sets no edge and the read starts the conversion at once.

## Ending a read

A regular group runs while ADSTART is set. In single mode with a software trigger the hardware clears ADSTART at the end of the sequence. With a hardware trigger, or in continuous mode, ADSTART stays set, so the group goes on converting until ADSTP stops it (RM0440 sections 21.4.15 and 21.4.17).

| Read end or abort | Stop | Wait |
|-------------------|------|------|
| Synchronous read, after its last conversion | ADSTP, if ADSTART is still set | bounded by the timeout; a stop that does not finish returns `timeout` |
| Synchronous read, a conversion that does not come in time (for example a hardware trigger that never came) | ADSTP, if ADSTART is still set | bounded by the timeout; the read returns `timeout` either way, and the group is not left armed |
| Interrupt read, its last conversion (single mode) | ADSTP, if ADSTART is still set | none: the interrupt only sets ADSTP |
| Normal (one-shot) DMA, transfer complete | ADSTP, if ADSTART is still set | none |
| Circular DMA, transfer complete | none: the group keeps running | none |
| Continuous interrupt read, each buffer filled | none: the group keeps running | none |
| `AbortRegular()`, and `AbortAll()` through it | ADSTP, if a group runs | bounded by the timeout; ignored when it expires, as the call returns nothing |

A read that starts first waits, bounded by the timeout, until ADSTART and ADSTP are both clear. A stop that a read end left pending is waited for and not issued again. A group that is still running is stopped and waited for before the new read sets ADSTART (RM0440 sections 21.4.10 and 21.4.15). The same wait stands before a restricted write, such as `WriteDmaRequest()` or a watchdog window. The interrupts never wait, because the millisecond tick may not advance in an interrupt.

An overrun calls `onError(Error::Overrun)` and does not end the read: the conversion goes on, and the read stays busy until `AbortRegular()`.

`AbortWatchDog()` does not change the state of the regular read. A one-rank read stays `busy` while its group runs on.

## Refused

| Call | Result |
|------|--------|
| `ConfigRegularGroup()` while the regular group runs (ADSTART set), after a wait for a stop that a read left pending | `busy`, nothing written. The read keeps running; `AbortRegular()` stops it first (RM0440 section 21.4.10) |
| `ConfigRegularGroup()` while the injected group runs (JADSTART set): SMPR and the sampling time need JADSTART = 0 (section 21.7.6) | `busy`, nothing written |
| `ConfigRegularGroup()` on a channel that is differential now, with the ADC enabled (ADEN set): DIFSEL needs ADEN = 0 (section 21.7.21) | `busy`, nothing written. A single-ended channel is not written to DIFSEL at all |
| `ConfigInjectedGroup()` while the injected group runs (JADSTART set): JSQR needs JADSTART = 0 (section 21.7.16) | `busy`, nothing written |
| `ConfigInjectedGroup()` while the regular group runs (ADSTART set), after a wait for a stop that a read left pending: SMPR needs ADSTART = 0 and JADSTART = 0 (section 21.7.6) | `busy`, nothing written. The read keeps running; `AbortRegular()` stops it first |
| `SetInjectedChannel()` with a rank outside 1 to 4 | `invalidParameter` |
| `SetWatchdog()` with a number outside 1 to 3, or a `low` above `high` | `invalidParameter` |
| `SetWatchdog()` with a `high` above the top of the range at the resolution | `invalidParameter` |
| `SetWatchdog()` on watchdogs 2 and 3 with a `low` that is not a multiple of 2 to the power `n - 8`, or a `high` that is not one less than such a multiple or `FullScale` | `invalidParameter` |
| `SetWatchdog()` with a channel above 18 unless `allChannels` | `invalidParameter` |
| `DisableWatchdog()` with a number outside 1 to 3 | `invalidParameter` |

The configuration calls check the whole group before they store or write anything, so a `busy` leaves every register and the stored parameters as they were, the trigger passed to `ConfigInjectedGroup(parameters, group)` included.

With a DMA set by `SetDMA()`, `ReadByteArrayAsync()` runs `CheckDma()` first and refuses a DMA that does not serve the instance, or does not match the direction, address mode or width, with `invalidParameter`. The DMA's circular mode sets the ADC's request mode (RM0440 section 21.4.26). A synchronous read and an interrupt read clear the request first, stopping a running conversion if needed (RM0440 sections 21.4.17 and 21.7.4), and do not restore it afterwards. See the [G4 paragraph of the ADC adapter page](../../../ADCAdapter.md).

## Deinitialization

`Deinitialization()` stops the conversions, the injected group and the interrupts of this ADC through `AbortAll()`, then resets the instance with `LL_ADC_DeInit()`. That call resets this instance's registers only, and it disables the ADC first (see its body in the vendor's `stm32g4xx_ll_adc.c`). The same call turns the instance's voltage regulator off and leaves the ADC in deep power-down, so the adapter does not call the regulator function itself.

- `beforePeripheryDeinitialization` runs first. A non-`ok` status is returned with nothing changed.
- `LL_ADC_CommonDeInit()` is never called. The common registers (the prescaler, the temperature sensor and VREFINT enables, and the multimode settings) are shared with the other ADC instances, so they stay as the BSP or `Initialization()` left them.
- When `LL_ADC_DeInit()` returns error, the call returns `error` and the state stays initialized. The interrupts that `AbortAll()` stopped stay stopped.
- `afterPeripheryDeinitialization` runs last, after the state is `deinitialized`.
- After a successful call, every operation that returns a status returns `noInit` until the next `SetParameters()`. The injected group is empty after the reset, so `StartInjected()` returns `noInit` until `ConfigInjectedGroup()` is called again.
- The destructor calls `Deinitialization()` when the adapter is initialized.
- The clock, the pins and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`.
