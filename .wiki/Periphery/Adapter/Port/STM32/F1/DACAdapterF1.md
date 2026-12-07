# DACAdapterF1

The [DAC adapter](../../../DACAdapter.md) on the STM32F1 DAC (RM0008 section 12), one channel per adapter object. The DAC is on the high-density, XL-density and connectivity-line parts only. The adapter is compiled only where `VHAL_STM32_F1_DAC` and the `DAC` macro of the part are both defined, so on the medium-density part (STM32F103xB) it is absent.

Header: `#include <Adapter/Port/STM32/F1/DACAdapterF1.h>`

Class: `DACAdapterF1`. Alias: `ADAC`. The constructor takes the DAC handle and the channel (1 or 2). Channel 1 is on PA4 and channel 2 on PA5 (RM0008 12.3).

The BSP does the following before the first `SetParameters()`:

- Enables the DAC clock (RCC_APB1ENR DACEN) and sets the output pin to analog mode.
- Enables the DMA2 clock when `WriteContinuous()` is used (see below).

The F1 DAC has no interrupt of its own (RM0008 section 12 has no status register), so the BSP does not forward a vector to `IrqHandler()`. `IrqHandler()` does nothing.

## Trigger source

An unset `Parameters::triggerSource` starts the channel on software. A named `TriggerSource` is written as its TSEL1 code (RM0008 Table 74). `TriggerSource::Timer6Trigger` is the code zero, so it selects TIM6 and is not the same as leaving the option unset.

| Source | TSEL1 | Note |
|--------|-------|------|
| `Timer6Trigger` | 000 | |
| `Timer8Trigger` | 001 | High-density parts only (the name exists when `TIM8` is defined). |
| `Timer3Trigger` | 001 | Connectivity-line parts only (the name exists when `TIM8` is not defined). |
| `Timer7Trigger` | 010 | |
| `Timer5Trigger` | 011 | |
| `Timer2Trigger` | 100 | |
| `Timer4Trigger` | 101 | |
| `InterruptLine9` | 110 | EXTI line 9. |
| `Software` | 111 | |

TSEL 001 is TIM8 TRGO on the high-density parts and TIM3 TRGO on the connectivity line, so the part decides which name exists. The trigger takes effect only after `EnableTrigger()`. TSEL cannot change while the channel is enabled (RM0008 12.3.8), so a configuration is written only while the channel is disabled.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Output buffer and trigger source. The channel is enabled only when the initialization succeeds. A refused configuration leaves the channel off without a report. |
| `Write(value)` | Writes a 12-bit right-aligned value to the holding register of the channel. |
| `Enable()`, `Disable()` | `Enable()` waits for the output to settle. |
| `EnableDMARequest()`, `DisableDMARequest()` | Sets or clears the channel's DMA request bit (DMAEN). The DMA channel is not configured by this adapter. |
| `EnableTrigger()`, `DisableTrigger()` | Sets or clears the trigger enable bit (TEN). |
| `GetDataRegisterAddress()` | The 12-bit right-aligned holding register (DHR12R1 at 0x08 of the DAC, DHR12R2 at 0x14), for a DMA peripheral address. |
| `WriteContinuous()`, `StopDMA()` | See below. |
| `IrqHandler()` | Does nothing; see above. |

## Continuous output

`WriteContinuous(buffer, count)` starts the DMA attached with `SetDMA()`. `count` is the number of 16-bit samples, and the DMA moves them to the holding register of the channel. `StopDMA()` stops the attached DMA, whatever it is, and clears the DMA request and the trigger of the channel.

The DMA channel is fixed by the DAC channel (RM0008 Table 79): channel 1 is on DMA2 channel 3 and channel 2 on DMA2 channel 4. Both requests share their channel with TIM6_UP and TIM7_UP, so the application must not enable those on the same DMA2 channel at the same time. The request is `DMAAdapterF1::Peripheral::DacChannel1` or `DacChannel2`.

`WriteContinuous()` refuses, with `invalidParameter` and without starting the channel:

- a channel that is not DMA2 channel 3 (channel 1) or DMA2 channel 4 (channel 2);
- a DMA whose request is not the DAC request of the channel;
- a DMA that is not memory to peripheral with 16-bit items;
- a DMA whose memory side does not increment, or whose peripheral side does;
- a DMA that is not circular, because a continuous output repeats the buffer;
- the software trigger, because one DMA request is made per software write and cannot clock a continuous output.

It returns `notAvailable` when no DMA is attached, and `busy` when the DMA is already running. A zero count, or one that is not a whole number of items, is refused by the DMA with `invalidParameter`.

A DAC DMA request is made only on an external trigger, and not on a software trigger, and a request that arrives before the last one is served is lost without an error (RM0008 section 12.3, DMA request).

## Not supported

- Noise and triangle wave generation. The contract has no wave option, so every `SetParameters()` writes the wave generation as off (WAVE1 cleared). A wave set with the LL functions is cleared by the next configuration.
- Dual-channel mode. The adapter writes the single-channel registers only, and the dual holding registers (DHR12RD, DHR12LD, DHR8RD) and the simultaneous trigger are not used.
- Sample-and-hold output mode and the internal output connection. The F1 has neither, so `SetParameters()` refuses them with `invalidParameter` and leaves the channel off.
- DMA underrun. The F1 DAC has no status register and no underrun flag (RM0008 section 12), so `Error::DmaUnderrun` is never reported.

## Deinitialization

`Deinitialization()` turns this channel off: it disables the channel's trigger and DMA request, then the channel itself. The other channel of the DAC keeps running. The configuration written by `Initialization()` stays in the channel's bits, and `SetParameters()` writes it again.

`LL_DAC_DeInit` is not called (`stm32f1xx_ll_dac.c`): it resets the whole DAC through the DAC clock's reset bit, which would stop both channels. The DMA of a continuous output is not stopped here either, because the DMA adapter owns it and stops it in its own `Deinitialization()`. The clock, the pin and the NVIC line stay with the BSP, in `afterPeripheryDeinitialization`.

`Write()`, `Enable()`, `Disable()`, `WriteContinuous()` and `StopDMA()` return `noInit` until `SetParameters()` brings the channel back. The destructor calls `Deinitialization()` only for an initialized channel.

## Errata

No DAC erratum is cited here. The three errata sheets have no DAC entry: ES096 Rev 15 (medium density, STM32F101x8/B, F102x8/B, F103x8/B), ES0340 Rev 17 (high density, STM32F101xC/D/E and F103xC/D/E) and ES022 Rev 11 (connectivity line, STM32F105xx and F107xx, the sheet saved as `es0119.txt`). Their tables of contents were checked, and the DAC is not listed in any of them.

## Size

The size probe is `size/SizeDacF1.cpp`, built for the Cortex-M3 of the F103 high-density part (`STM32F103xE`) at `-Os` with the CMSIS headers of the part. The text, data and bss of the object:

| Object | text | data | bss |
|--------|------|------|-----|
| `SizeDacF1.o` | 3951 | 4 | 392 |

The connectivity-line branch (`Timer3Trigger`) is compiled against the `STM32F107xC` headers in a separate check, not in this probe.
