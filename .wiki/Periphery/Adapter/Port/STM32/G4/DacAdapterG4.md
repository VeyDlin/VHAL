# DacAdapterG4

The [DAC adapter](../../../DacAdapter.md) on the STM32G4 DAC channels. The adapter is `DacAdapter<DAC_TypeDef, ADma>`, so the DMA is the `DmaAdapterG4` attached with `SetDma()`.

Both channels of one DAC instance, written as one unit with one DMA, are the [DacPairAdapter](../../../DacPairAdapter.md) (`DacPairAdapterG4`). A `DacAdapterG4` on the same instance must not run while a pair is initialized; the reasons are on that page.

Header: `#include <Adapter/Port/STM32/G4/DacAdapterG4.h>`

Alias: `ADac`. The constructor takes the DAC instance and the channel: `ADac dac1ch1 = { DAC1, 1 };`.

Enabled by `#define VHAL_STM32_G4_DAC`, which `Periphery/Adapter/Port/STM32/Adapter.h` checks before it includes the port.

## Continuous Output

`WriteContinuous(uint16* buffer, uint32 count)` starts the DMA. `count` is the number of 16-bit samples. The DMA moves them to the data holding register, 12 bits right aligned.

Before it starts the DMA, the adapter checks the attached DMA with `CheckPeripheral()`:

| Check | Required value |
|-------|----------------|
| Request | The DMAMUX request of this channel: `Dac1Channel1`/`Dac1Channel2` on DAC1, `Dac2Channel1` on DAC2 channel 1, `Dac3Channel1`/`Dac3Channel2` on DAC3 and `Dac4Channel1`/`Dac4Channel2` on DAC4, where the chip has them |
| Direction | `MemoryToPeripheral` |
| Peripheral width | 16 bits |
| Memory width | 16 bits |

A DMA that does not match is refused with `invalidParameter`, and the DAC is not started. The DMA must also be circular (`circularMode`): a normal-mode DMA stops after one pass of the buffer, so it is refused with `invalidParameter` too. A byte-width DMA is refused, so the 16-bit count is never doubled into twice the transfers. A DAC instance or channel with no request in the table is refused with `invalidParameter`.

The adapter does not set the DMAMUX request or the widths. The application configures the DMA with `SetParameters()`.

## Refused

| Call | Result |
|------|--------|
| `WriteContinuous()` with no DMA attached | `notAvailable` |
| `WriteContinuous()` with a DMA that does not match the table above | `invalidParameter` |
| `WriteContinuous()` while the DMA runs | `busy` (from the DMA adapter) |
| `StopDma()` with no DMA attached | `notAvailable` |

## Errors

A DMA underrun calls `onError` with `Error::DmaUnderrun`. The adapter clears the underrun flag after the call.

## Deinitialization

`Deinitialization()` turns this channel off: its output enable, its trigger, its DMA request and its DMA underrun interrupt. The other channel keeps its bits. `LL_DAC_DeInit()` is not called, because it resets both channels (it pulses the DAC instance's RCC reset bit; see its body in the vendor's `stm32g4xx_ll_dac.c`). The DMA stream is not stopped either: the DMA adapter owns it and stops it in its own `Deinitialization()`. The clock, the pin and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`.

- `beforePeripheryDeinitialization` runs first. A non-`ok` status is returned with nothing changed.
- `afterPeripheryDeinitialization` runs last, after the channel is off and the state is `deinitialized`.
- After a successful call, `Write`, `Enable`, `Disable`, `WriteContinuous` and `StopDma` return `noInit` until the next `SetParameters()`. `SetParameters()` enables the channel again after its state is `initialized`.
- The destructor turns an initialized channel off.
