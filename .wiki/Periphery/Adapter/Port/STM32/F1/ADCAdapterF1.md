# ADCAdapterF1

The [ADC adapter](../../../ADCAdapter.md) on the STM32F1 ADC (RM0008 section 11). The regular group, the injected group, the analog watchdog and the calibration are supported. The F1 converts 12 bits only, so the other resolutions are refused.

Header: `#include <Adapter/Port/STM32/F1/ADCAdapterF1.h>`, enabled by `VHAL_STM32_F1_ADC`.

Class: `ADCAdapterF1`. Alias: `AADC`. The constructor takes the ADC handle (`ADC1` or `ADC2`).

The BSP does the following before the first `SetParameters()`:

- Enables the ADC clock, and sets the ADC prescaler so that the ADC clock is at most 14 MHz (RM0008 11.3.2, DS5319 Table 47). The conversion times in the sampling table below assume 14 MHz.
- Sets the input pins to analog mode.
- Sets `TSVREFE` in `ADC1` when the temperature sensor or `VREFINT` is converted. RM0008 11.12.3 says the bit enables both internal channels, and it exists on `ADC1` only (RM0008 11.3.6).
- Enables the ADC interrupt in the NVIC and calls `IrqHandler()` from it, when the asynchronous calls are used.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Resolution 12 bits only; data alignment; scan mode. Any other resolution is `invalidParameter`. |
| `Calibration()` | Reset calibration, then calibration, with the waits of RM0008 11.4. Starts the ADC first. |
| `ConfigRegularGroup()`, `SetRegularChannel()` | Regular sequence of up to 16 channels, single or continuous conversion, software or external trigger. |
| `Read<T>()`, `ReadArray<T>()` | Blocking single read, see below. |
| `ReadAsync<T>()`, `ReadArrayAsync<T>()` | Interrupt-driven read of the regular group. |
| `AbortRegular()` | Stops the asynchronous regular read. |
| `IrqHandler()` | Serves the end of a regular conversion, the end of an injected group and the watchdog. Each handler runs only when its interrupt is enabled. |
| `ConfigInjectedGroup()`, `SetInjectedChannel()`, `InjectedInitialization()` | Injected group of up to 4 channels, see below. |
| `StartInjected()`, `ReadInjected()`, `ReadInjectedGroup()` | Start the group, read one rank, or start and read the whole group, see below. |
| `SetWatchdog()`, `DisableWatchdog()`, `AbortWatchDog()` | Analog watchdog, see below. |

### Resolution and alignment

The F1 has no resolution setting, so the adapter always converts 12 bits. `SetParameters()` returns `invalidParameter` for 6, 8, 10, 14 or 16 bits, and the registers are not written. The data alignment is CR2.ALIGN, and the scan mode is CR1.SCAN.

### Calibration

`Calibration()` starts the ADC if it is off, waits for `tSTAB` (at most 1 us, DS5319 Table 47), sets RSTCAL and waits for the part to clear it, then sets CAL and waits for the part to clear it (RM0008 11.4). Each wait ends with the adapter timeout (`SetTimeout()`), and returns `timeout`. The calibration takes 83 ADC cycles, which is 5.9 us at 14 MHz (DS5319 Table 47). The F1 LL library has no reset-calibration function, so the adapter writes CR2 for RSTCAL itself.

### Blocking read

The blocking read starts one software conversion when the regular trigger is software, then waits for each end of conversion with the adapter timeout (`SetTimeout()`). Each result is 12 bits in two bytes, low byte first. A read of `size` bytes gets `size / 2` results.

The sequence of the regular group converts once per start, so a read asks for at most as many results as the group has ranks. A read that asks for more ends with `timeout`. With an external trigger the read arms it (see [External regular trigger](#external-regular-trigger)): the read waits for a trigger event and times out if none comes.

The first use enables the ADC and waits for `tSTAB`. The blocking read returns `busy` while an asynchronous read runs, and `invalidParameter` when the size is less than one result.

### Asynchronous read

The asynchronous read has the same size rule: a size below one result returns `invalidParameter`, and the conversion is not started. A buffer of one byte is refused, since one result takes two bytes. The end-of-conversion interrupt takes each result into the buffer, and calls `onInterrupt(Irq::Conversion, 0)` when the buffer is full.

### Regular group by DMA

The DMA path exists only with `#define VHAL_STM32_F1_DMA`. Without it the adapter has no `SetDMA()` override and no DMA code, and the interrupt read is the only asynchronous read.

With a DMA set by `SetDMA()`, `ReadByteArrayAsync()` reads the regular data register into the buffer with the DMA, and the end-of-conversion interrupt stays off. The DMA is checked first. `ADC1` takes the request of DMA1 channel 1, and `ADC3` the request of DMA2 channel 5 (RM0008 13.3.7, Tables 78 and 79). `ADC2` has no DMA request (RM0008 11.8), so a DMA set on it returns `notSupported`. The DMA must move peripheral-to-memory with a fixed peripheral address, and its item is a halfword.

The F1 has no DDS bit and no overrun flag (RM0008 11.12.1 and 11.12.3). The request is CR2.DMA, set at each start, and a normal DMA clears it at its transfer complete, so the next start begins clean; a circular DMA keeps it. A complete transfer calls `onInterrupt(Irq::Conversion, 0)` once. A DMA error calls `onError(Error::Overrun)`, because the data did not reach memory. `AbortRegular()` stops the DMA and clears CR2.DMA.

### External regular trigger

The external regular trigger is EXTTRIG in CR2 (RM0008 11.12.3, bit 20: "0: Conversion on external event disabled"). The F1 converts on the rising edge of the event only (RM0008 11.7), so the adapter arms EXTTRIG with no edge field. The software trigger is started by SWSTART and is not changed by the reads below.

- Armed when a read starts: the blocking read, the asynchronous read by interrupt and the asynchronous read by DMA each set EXTTRIG before they wait for the event.
- Disarmed when the read is over: the blocking read on return, with or without a result; the interrupt read at its last conversion in single mode; the DMA read at its transfer complete in normal mode, in either continuous mode, or at a DMA error.
- Stays armed until `AbortRegular()`: a circular DMA and a continuous interrupt read keep EXTTRIG set after their transfer or conversions, so the next event converts into the buffer.
- Cleared when the regular group is configured: `ConfigRegularGroup()` clears a leftover EXTTRIG after it writes the source, and a read arms it again.
- Cleared by `AbortRegular()` and by `Deinitialization()`.

### Injected group

`ConfigInjectedGroup(parameters, group)` sets the trigger and the continuous mode, then the channels. `ConfigInjectedGroup(list)` keeps the default parameters, which are a software trigger and a single conversion. A group takes up to 4 channels; a fifth is refused with `invalidParameter`.

The injected trigger is the `InjectedTriggerSource` struct, not `TriggerSource`. Its codes are the JEXTSEL codes of RM0008 Table 68, which are not the regular codes.

The channels are written to JSQR right-aligned (RM0008 11.12.12): a group of two takes the slots JSQ3 and JSQ4, and the result of the first channel of the group is in JDR1. The sampling time of each channel goes to SMPR when the channel is set.

- `StartInjected()`: with a software trigger it starts a conversion, with an external trigger it arms the trigger (the edge is set to rising). It enables the end-of-sequence interrupt, so `onInterrupt(Irq::Injected, 0)` runs when the group ends. The interrupt is disabled after the end in single mode, and `AbortInjected()` disables it in any mode. It returns `noInit` before a group is configured.
- `ReadInjected(rank)`: returns the JDR of the rank, 1 to 4, as `Result<uint16>`. The rank is the position of the channel in the group. Any other rank is `invalidParameter`.
- `ReadInjectedGroup(out)`: enables the ADC if needed, starts the group, waits for its end with the adapter timeout, then copies the result of each rank into `out`. `out` shorter than the group is `invalidParameter`, and the wait ends with `timeout`.

### Sampling time

`SetRegularChannel()` and `SetInjectedChannel()` take the longest sampling time the caller allows, in nanoseconds, and pick the shortest F1 sampling time that is at least that long. The table is the one at the 14 MHz ADC clock (DS5319 Table 47), rounded up to the next nanosecond:

| Cycles | Time at 14 MHz |
|--------|----------------|
| 1.5 | 108 ns |
| 7.5 | 536 ns |
| 13.5 | 965 ns |
| 28.5 | 2036 ns |
| 41.5 | 2965 ns |
| 55.5 | 3965 ns |
| 71.5 | 5108 ns |
| 239.5 | 17108 ns |

A time of 0 takes the shortest entry, and a time above the longest entry takes the longest. The function returns the time it chose. A slower ADC clock lengthens each cycle, so the chosen time is then a minimum, not a bound.

### Analog watchdog

The F1 has one analog watchdog, number 1. `SetWatchdog()` takes `WatchdogParameters`:

- `number` must be 1; any other number is `invalidParameter`. `DisableWatchdog()` checks the same.
- `low` must not exceed `high`. The thresholds are 12-bit result units, compared before the alignment (RM0008 11.3.7). `FullScale` (the default `high`) is 4095, and any other `high` above it is `invalidParameter`.
- `allChannels` guards every regular channel (CR1 AWDSGL clear). Otherwise `channel` guards one channel (AWDCH). The F1 has channels 0 to 17, so a channel of 18 or more is `invalidParameter`.

`SetWatchdog()` writes the thresholds, selects the channels, clears the flag and enables the watchdog and its interrupt. The interrupt calls `onInterrupt(Irq::Watchdog, 1)`. `DisableWatchdog()` and `AbortWatchDog()` clear the enable, the interrupt and the flag.

### Reconfiguring a running ADC

Reconfiguring an enabled ADC starts no conversion. RM0008 11.12.3 says that a write which keeps ADON at 1 and changes no other bit starts a regular conversion. So every CR2 change goes through one private helper, `ModifyControlRegisterTwo()`, which writes CR2 only when the value changes. The ADC enable (ADON from 0 to 1) only powers the ADC up (RM0008 11.3.1), so it is not a start. The software starts (SWSTART and JSWSTART) are the only starts the adapter makes, in the blocking and asynchronous reads and in `StartInjected()`.

## Not supported

- Dual ADC mode: the adapter never sets DUALMOD (RM0008 11.9), so `ADC1` and `ADC2` each work alone. The dual modes are not configured.
- DMA of the blocking read: `ReadArray<T>()` is polled, one result at a time. The DMA path is the asynchronous regular read only (see Regular group by DMA).
- ADC3: its external trigger sources are RM0008 Table 69, which the adapter does not map. The constructor takes `ADC1` or `ADC2`.
- Overrun: the F1 has no overrun flag, so the interrupt path never calls `onError(Error::Overrun)`. Only a DMA error reports it (see Regular group by DMA).
- Sampling event: `SetSamplingEvent()` returns `notSupported`. The F1 has no end-of-sampling flag or interrupt (RM0008 11.11 and 11.12.1). `AbortSampling()` does nothing.
- Configuration-ready interrupt: `AbortConfigurationReady()` does nothing.
- Common sampling: `ConfigCommonSampling()` is not implemented (see the TODO in `ADCAdapter.h`).

## Deinitialization

`Deinitialization()` ends the conversions (`AbortAll()`), disables the instance when it is on, and writes the instance's registers back to their reset values in the order of `LL_ADC_DeInit` (`stm32f1xx_ll_adc.c`): the status flags, CR1, CR2, the sampling times, the offsets, the watchdog thresholds and the sequences. The stored parameters are kept, and `SetParameters()` brings the instance back.

`LL_ADC_DeInit` is not called. On the F1 it also clears `DUALMOD` in CR1, the dual mode of the ADC1 and ADC2 pair, and `TSVREFE` in CR2, the temperature sensor and VREFINT enable. Both are shared, so the port keeps them. The clock of the ADC, its pins and its NVIC line stay with the BSP, in `afterPeripheryDeinitialization`.

`Calibration()`, `SetWatchdog()`, `DisableWatchdog()`, `StartInjected()`, `ReadInjected()`, `ReadInjectedGroup()` and `SetSamplingEvent()` return `noInit` until `SetParameters()` brings the instance back. The destructor calls `Deinitialization()` only for an initialized instance.

## Errata

The numbers are those of the summary table and the contents of ES096 Rev 15 (STM32F101x8/B, F102x8/B and F103x8/B, "Errata sheet"). The body text of the sheet repeats the headings one number off in places, so the contents numbers are used here.

Limits, with no adapter workaround:

- ES096 2.5.1 (voltage glitch on ADC input 0; ES0340 2.6.1 and ES022 2.5.1 give the same item): a glitch of under 150 mV, about 10 ns, is generated on PA0 at the start and the end of an injected sequence, whatever the channels. The sheet gives no workaround. The glitch does not change the injected results in single ADC mode. A PA0 used as a digital input is not seen as a spurious transition when it is driven through less than 5 kOhm. The adapter cannot check that source impedance, so the BSP keeps it below 5 kOhm for a digital PA0 while injected conversions run. The sheet's advice for dual mode (channel 0 as an injected channel) does not apply, because the adapter does not configure dual mode.

## Size

The size probe is `size/SizeAdcF1.cpp`, built for the Cortex-M3 of the F103 at `-Os` with the CMSIS headers of the part. The text, data and bss of the object:

| Object | text | data | bss |
|--------|------|------|-----|
| `SizeAdcF1.o` | 3626 | 4 | 136 |
