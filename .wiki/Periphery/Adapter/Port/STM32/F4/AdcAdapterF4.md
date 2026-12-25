# AdcAdapterF4

The [ADC adapter](../../../AdcAdapter.md) on the STM32F4 ADC. The regular group, the injected group and the analog watchdog 1 are supported; calibration is not.

Header: `#include <Adapter/Port/STM32/F4/AdcAdapterF4.h>`

Class: `AdcAdapterF4`. Alias: `AAdc`. The constructor takes the ADC handle (`ADC1`, `ADC2` or `ADC3`).

The BSP does the following before the first `SetParameters()`:

- Enables the ADC clock and sets the input pins to analog mode.
- Sets the common registers, which all ADCs share: the prescaler (`ADCPRE` in `CCR`) and the temperature sensor and `VREFINT` path (`TSVREFE`). `SetParameters()` keeps a prescaler that the BSP has set. When it finds the reset value, a division by 2, it sets a division by 4.
- Enables the ADC interrupt in the NVIC and calls `IrqHandler()` from it, when the asynchronous calls are used.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Resolution 6, 8, 10 or 12 bits; data alignment; scan mode. |
| `ConfigRegularGroup()`, `SetRegularChannel()` | Regular sequence of up to 16 channels, single or continuous conversion, software or external trigger. |
| `Read<T>()`, `ReadArray<T>()` | Blocking single read, see below. |
| `ReadAsync<T>()`, `ReadArrayAsync<T>()` | Interrupt-driven read of the regular group. |
| `AbortRegular()` | Stops the asynchronous regular read. |
| `IrqHandler()` | Serves the end of a regular conversion, the end of an injected group, the watchdog and the overrun flag. Each handler runs only when its interrupt is enabled. |
| `ConfigInjectedGroup()`, `SetInjectedChannel()`, `InjectedInitialization()` | Injected group of up to 4 channels, see below. |
| `StartInjected()`, `ReadInjected()`, `ReadInjectedGroup()` | Start the group, read one rank, or start and read the whole group, see below. |
| `SetWatchdog()`, `DisableWatchdog()`, `AbortWatchDog()` | Analog watchdog 1, see below. |

### Blocking read

The blocking read starts one software conversion when the regular trigger is software, then waits for each end of conversion with the adapter timeout (`SetTimeout()`). Each result takes the byte count of the resolution, low byte first. A read of `size` bytes gets `size / bytes` results.

The sequence of the regular group converts once per start, so a read asks for at most as many results as the group has ranks. A read that asks for more ends with `timeout`. With an external trigger the read arms it (see [External regular trigger](#external-regular-trigger)): the read waits for a trigger event and times out if none comes.

The first use enables the ADC and waits for the stabilisation delay. The blocking read returns `busy` while an asynchronous read runs, and `invalidParameter` when the size is less than one result.

### Asynchronous read

The asynchronous read has the same size rule: a size below one result returns `invalidParameter`, and the conversion is not started. A buffer of one byte at 12-bit resolution is refused, since one result takes two bytes.

### Injected group

`ConfigInjectedGroup(parameters, group)` sets the trigger and the continuous mode, then the channels. `ConfigInjectedGroup(list)` keeps the default parameters, which are a software trigger and a single conversion. A group takes up to 4 channels; a fifth is refused with `invalidParameter`.

The channels are written to JSQR right-aligned (RM0383 section 11.12.12): a group of two takes the slots JSQ3 and JSQ4, and the result of the first channel of the group is in JDR1. The sampling time of each channel goes to SMPR when the channel is set.

- `StartInjected()`: with a software trigger it starts a conversion, with an external trigger it arms the trigger (the edge is set to rising). It enables the end-of-sequence interrupt, so `onInterrupt(Irq::Injected, 0)` runs when the group ends. The interrupt is disabled after the end in single mode, and `AbortInjected()` disables it in any mode. It returns `noInit` before a group is configured.
- `ReadInjected(rank)`: returns the JDR of the rank, 1 to 4, as `Result<uint16>`. The rank is the position of the channel in the group. Any other rank is `invalidParameter`.
- `ReadInjectedGroup(out)`: enables the ADC if needed, starts the group, waits for its end with the adapter timeout, then copies the result of each rank into `out`. `out` shorter than the group is `invalidParameter`, and the wait ends with `timeout`.

The external trigger uses the injected JEXTSEL codes of RM0383 Table 43, which are not the regular codes of `TriggerSource`. Pass those codes as the `TriggerSourceOption` value. The `TriggerSource` struct has the regular codes only.

### Analog watchdog

The F4 has one analog watchdog, number 1. `SetWatchdog()` takes `WatchdogParameters`:

- `number` must be 1; any other number is `invalidParameter`. `DisableWatchdog()` checks the same.
- `low` must not exceed `high`. The thresholds are in result units at the current resolution, right aligned as `Read` returns them, so at 8 bits the range is 0 to 255. `FullScale` (the default `high`) is the top of that range, and any other `high` above it is `invalidParameter`. The F4 compares before alignment, so the register takes the value as it is (RM0383 section 11.3.7), and a resolution above 12 bits, which HTR and LTR cannot hold, is refused.
- `allChannels` guards every regular channel (CR1 AWDSGL clear). Otherwise `channel` guards one regular channel (AWDCH), and a channel above 18 is `invalidParameter`.

`SetWatchdog()` writes the thresholds, selects the channels, clears the flag and enables the watchdog and its interrupt. The interrupt calls `onInterrupt(Irq::Watchdog, 1)`. `DisableWatchdog()` and `AbortWatchDog()` clear the enable, the interrupt and the flag. `AbortWatchDog()` turns the watchdogs and their interrupts off, and leaves the overrun interrupt as it is.

### External regular trigger

The external regular trigger is EXTEN in CR2 (RM0383 11.6, Table 41; bits 29:28 of CR2, RM0383 11.12.3: "00: Trigger detection disabled"). The regular `TriggerSource` carries no edge, so the adapter arms the rising edge (EXTEN 01, the header's `LL_ADC_REG_TRIG_EXT_RISING`, stm32f4xx_ll_adc.h line 679). The software trigger is started by SWSTART and is not changed by the reads below.

The port decides software from the source it configured (`regularParameters.triggerSource`), not from EXTEN. EXTEN 00 is also the disabled external trigger (RM0090 13.6, Table 67; RM0383 11.6, Table 41), and the header's `LL_ADC_REG_IsTriggerSourceSWStart` reads EXTEN alone (stm32f4xx_ll_adc.h line 2222). A configured external source therefore never starts by SWSTART, and a configured software source is never armed.

- Armed when a read starts: the blocking read, the asynchronous read by interrupt and the asynchronous read by DMA each set EXTEN before they wait for the event.
- Disarmed when the read is over: the blocking read on return, with or without a result; the interrupt read at its last conversion in single mode; the DMA read at its transfer complete in normal mode, in either continuous mode, or at a DMA error.
- Stays armed until `AbortRegular()`: a circular DMA and a continuous interrupt read keep EXTEN set after their transfer or conversions.
- Cleared by `AbortRegular()` and by `Deinitialization()`.

## Deinitialization

`Deinitialization()` ends the regular and injected groups, disables this ADC instance, and writes the instance's registers back to their reset values. The sequence follows `LL_ADC_DeInit` in the vendor's `stm32f4xx_ll_adc.c`, without its last step. That step clears CCR, which holds TSVREFE and ADCPRE for every ADC instance, so the adapter leaves CCR alone and the other instances keep their temperature sensor, VREFINT and prescaler settings. The cached state, including the injected length, returns to that of a fresh adapter, and the parameters stay.

The BSP's `afterPeripheryDeinitialization` turns off the ADC clock and sets the pins back. The destructor calls `Deinitialization()` only after a successful `SetParameters()`. Every method that returns a status returns `noInit` until the next `SetParameters()`.

## Not supported

- Calibration: `Calibration()` returns `notSupported`.
- Sampling event: `SetSamplingEvent()` returns `notSupported`. The F4 has no end-of-sampling flag or interrupt (RM0383 section 11.12.1 lists the ADC_SR bits, and Table 44 lists the interrupts). `AbortSampling()` does nothing.
- Configuration-ready interrupt: `AbortConfigurationReady()` does nothing.

The asynchronous read uses the DMA when one is set with `SetDma()`, and is interrupt-driven otherwise. The DMA path exists only with `#define VHAL_STM32_F4_DMA`; without it the adapter has no `SetDma()` override and no DMA code. The DMA rules are in [AdcAdapter](../../../AdcAdapter.md).
