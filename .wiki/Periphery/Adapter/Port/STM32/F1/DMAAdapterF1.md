# DMAAdapterF1

The [DMA adapter](../../../DMAAdapter.md) on the STM32F1 DMA controllers: DMA1 with channels 1 to 7, and DMA2 with channels 1 to 5 on the high-density and connectivity parts (RM0008, section 13).

Header: `#include <Adapter/Port/STM32/F1/DMAAdapterF1.h>`

Class: `DMAAdapterF1`. Alias: `ADMA`. The constructor takes the controller (`DMA1` or `DMA2`) and the channel number, 1 to 7 on DMA1 and 1 to 5 on DMA2. `DMA2` is not defined on the medium-density parts, so the DMA2 code is not compiled there.

The F1 has channels, not streams, and no request selector. A peripheral's request is wired to one channel (RM0008, section 13.3.7, Table 78 for DMA1 and Table 79 for DMA2). `DMAAdapterF1::Peripheral` names each request, and the request code carries its controller and channel. `Initialization()` returns `invalidParameter` for a request that is not wired to the channel of the adapter, so a USART1 transmit on DMA1 channel 3 is refused before any register is written. Memory-to-memory has no request and skips that check.

The class is a standalone adapter with its own copy of the code. The F4 and G0 adapters are separate copies, kept apart on purpose.

## What the BSP must do

- Enable the DMA clock (RCC_AHBENR `DMA1EN` or `DMA2EN`) before the first `SetParameters()`. The adapter does not configure the RCC tree. While the clock is off, `SetParameters()` and `StartTransfer()` return `notReady`.
- Enable the NVIC line of each channel the adapter uses and call `IrqHandler()` of the adapter that owns the channel from it. The vectors are `DMA1_Channel1_IRQn` to `DMA1_Channel7_IRQn` and `DMA2_Channel1_IRQn` to `DMA2_Channel3_IRQn`. On the parts where DMA2 channels 4 and 5 share one vector (`DMA2_Channel4_5_IRQn`), that vector calls `IrqHandler()` of both adapters. The connectivity line has `DMA2_Channel4_IRQn` and `DMA2_Channel5_IRQn` separately.
- Enable the request in the peripheral. The DMA request of a USART, SPI or I2C is switched on by the peripheral's own DMA bit, which the data adapter sets when it uses DMA.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Returns `busy` while the channel is enabled. Otherwise installs the parameters and writes the direction, the mode, the priority, the increment modes and the widths. |
| `StartTransfer()`, `Start()` | Programs the addresses and the count, clears the stale flags of the channel, enables the transfer error interrupt and the requested completion and half-transfer interrupts, and sets EN. The size is counted in items of the width. |
| `Stop()` | Clears EN. The run is over; `GetStatus()` then reports `stop`. Returns `noInit` after `Deinitialization()`. |
| `GetStatus()` | `error` after a transfer error. Circular: `ok` while the channel is enabled, `stop` once it is stopped. Normal: `ok` after completion, `busy` while it runs, `stop` when it was stopped before completion. Returns `noInit` after `Deinitialization()`. |
| `Deinitialization()` | See below. |
| `IrqHandler()` | A transfer error disables the channel and calls `onError`. A half-transfer and a completion call `onHalfTransfer` and `onTransferComplete`. A normal-mode run ends at completion. A stopped channel clears its flags and reports nothing. |
| `IsRunCircular()` | Latched by `StartTransfer()`, so an interrupt reads the run mode the channel was started with. |

## Not supported

- FIFO and bursts. The F1 DMA has neither (RM0008, section 13).
- Different widths on the two sides. `SetParameters()` returns `invalidParameter` when the peripheral width differs from the memory width. RM0008 section 13.3.4 (Table 76) describes the alignment the hardware does for unequal sizes; the port does not use it.
- Counts above 65535 items, and sizes that are not a whole number of items. Both return `invalidParameter` and write nothing.
- A configuration change while a run is active. The channel is write-protected while EN is set, so `SetParameters()` and `StartTransfer()` return `busy`. Call `Stop()` first, then retry.
- Memory-to-memory in circular mode (RM0008, section 13.3.3). It returns `notSupported`.

## Deinitialization

`Deinitialization()` disables the channel and its three interrupts, then calls `LL_DMA_DeInit` on this channel's number (`stm32f1xx_ll_dma.c`). That function resets this channel's CCR, CNDTR, CPAR and CMAR, and clears the channel's flags through its CGIF bit. It has no all-channels path on F1, so the controller and the other channels are not reset. The stored parameters are kept, and `SetParameters()` brings the channel back.

`Stop()`, `GetStatus()` and `Start()` return `noInit` until then. The destructor calls `Deinitialization()` only for an initialized channel. An LL error returns `error` and leaves the state as it was. The clocks and the NVIC line stay with the BSP, in `afterPeripheryDeinitialization`.

## Errata

- ES096 section 2.4.1, ES0340 2.4.1 and ES022 2.4.1: clearing the global flag GIF of an active channel can make its automatic disable fail and omit the TEIF flag. The port does not write CGIF while a run is active. It clears TCIF, HTIF and TEIF by their own bits, and disables the channel itself when a transfer error is seen. `Deinitialization()` writes CGIF only after it has disabled the channel.
- ES096 section 2.4.2, ES0340 2.4.2 and ES022 2.4.2: the DMA registers must be accessed as aligned 32-bit words. The port uses the LL functions and 32-bit register writes only.
- ES0340 2.11.4 and ES022 2.10.2 (SPI CRC corrupted when another peripheral on the same DMA channel runs a transfer near its end): the adapter has no CRC, so the SPI case is not reached. The peripherals that share a channel are those of RM0008's request table, so a BSP that uses CRC on SPI with DMA must check that table for its channel.

## Interrupts

The transfer error interrupt is always enabled during a run, because it stops the channel in hardware. The completion interrupt follows `enableTransferCompleteIT`, which defaults to on. The half-transfer interrupt is enabled for a run only when `onHalfTransfer` is set at `StartTransfer()` time. In normal mode it is switched off after its first event.

A completion or half-transfer flag is cleared by the handler only when its interrupt is enabled. A flag of a disabled interrupt stays set, so `GetStatus()` still reports the completion.
