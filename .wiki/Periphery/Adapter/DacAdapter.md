# DacAdapter

Abstract adapter for DAC (Digital-to-Analog Converter) peripherals. Supports single-shot and continuous (DMA-driven) output with configurable buffer, trigger source, and output connection.

Header: `#include <Adapter/DacAdapter.h>`

## Template Parameters

```cpp
template<typename HandleType, typename DmaHandleType = void*>
class DacAdapter : public IAdapter;
```

## Parameters

```cpp
struct Parameters {
    OutputBuffer outputBuffer = OutputBuffer::Enable;
    OutputConnection outputConnection = OutputConnection::External;
    OutputMode outputMode = OutputMode::Normal;
    TriggerSourceOption triggerSource = {};
};
```

| Field | Options | Default | Description |
|-------|---------|---------|-------------|
| `outputBuffer` | `Enable`, `Disable` | `Enable` | Output buffer amplifier |
| `outputConnection` | `External`, `Internal` | `External` | Output routing |
| `outputMode` | `Normal`, `SampleHold` | `Normal` | Conversion mode |
| `triggerSource` | `TriggerSourceOption` | — | Trigger for conversion start (platform-specific) |

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Error` | `None`, `DmaUnderrun` | Error types |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `void` | Apply configuration and enable output |
| `Write(uint16 val)` | `ResultStatus` | Set output value |
| `Enable()` | `ResultStatus` | Enable DAC channel |
| `Disable()` | `ResultStatus` | Disable DAC channel |
| `SetDma(DmaHandleType* dma)` | `void` | Attach DMA adapter |
| `EnableDmaRequest()` | `void` | Enable DMA requests |
| `DisableDmaRequest()` | `void` | Disable DMA requests |
| `EnableTrigger()` | `void` | Enable conversion trigger |
| `DisableTrigger()` | `void` | Disable conversion trigger |
| `WriteContinuous(uint16* buffer, uint32 count)` | `ResultStatus` | Start continuous DMA output |
| `StopDma()` | `ResultStatus` | Stop DMA output |
| `GetDataRegisterAddress()` | `uint32` | Get the DAC data holding register address for an external DMA source |
| `IrqHandler()` | `void` | Call from DAC IRQ |
| `Deinitialization()` | `ResultStatus` | Turn the channel off (F4 and G0 only, see below) |

## Deinitialization on F4

`Deinitialization()` turns this channel off: its output enable, its trigger, its DMA request and its underrun interrupt. The other channel is not touched. `LL_DAC_DeInit()` is not called, because it resets both channels. The DMA stream is not stopped either: the DMA adapter owns it and stops it in its own `Deinitialization()`. The DAC clock, the pin and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`. A failing before-hook changes nothing. After a successful call, `Write`, `Enable`, `Disable`, `WriteContinuous` and `StopDma` return `noInit` until the next `SetParameters()`. The destructor turns an initialized channel off.

## Deinitialization on G0

`Deinitialization()` turns this channel off with the same steps as on F4: the underrun interrupt, the DMA request and the trigger of the channel are disabled, then the channel is disabled (`LL_DAC_Disable`). `LL_DAC_DeInit()` is not called, because on G0 it resets the whole DAC, both channels. The DMA channel is left to its DMA adapter, and the clock, the pin and the NVIC line to the BSP's `afterPeripheryDeinitialization`. The `noInit` and destructor rules are the same as on F4.

## Deinitialization on ESP32

`Deinitialization()` deletes the oneshot channel with `dac_oneshot_del_channel()`. The driver keeps the handle when the delete fails (`components/esp_driver_dac/dac_oneshot.c` returns before it frees the handle), so the adapter keeps the handle too and returns `error`, and a second call finishes the work. After a successful call, `Write()`, `Enable()` and `Disable()` return `noInit` until the next `SetParameters()`. `Disable()` is not a deinitialization: it deletes the channel too, but the adapter stays initialized and `Enable()` creates the channel again. The destructor calls `Deinitialization()` only for an initialized adapter.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onError` | `Callback::Function<void(Error)>` | DMA underrun error |

Replace a callback while its interrupt may run with its setter: `SetOnError(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static ADac dac1;
};

// Bsp.cpp
ADac Bsp::dac1 = { DAC, 1 }; // DAC peripheral, channel 1

void Bsp::InitAdapterPeripheryEvents() {
    dac1.beforePeripheryInitialization = []() {
        LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_DAC1);
        AGpio::AnalogInit({ GPIOA, 4 }); // DAC output pin

        return ResultStatus::ok;
    };
}
```

## Usage Example

```cpp
Bsp::dac1.SetParameters({
    .outputBuffer = ADac::OutputBuffer::Enable,
    .outputConnection = ADac::OutputConnection::External
});

// Set output voltage (12-bit: 0..4095)
Bsp::dac1.Write(2048); // ~Vref/2

// Continuous waveform via DMA
uint16 sineTable[256] = { /* ... */ };
// Assuming a compatible DMA adapter has been attached and configured:
Bsp::dac1.WriteContinuous(sineTable, 256);
```

`GetDataRegisterAddress()` is public for DMA setups triggered externally, such as a timer-triggered transfer. Continuous output through `WriteContinuous()` uses the attached DMA adapter. On STM32 F4, G0 and G4, `count` is in 16-bit samples. The DMA must carry the request of this channel, move memory-to-peripheral, and use 16-bit widths on both sides. Otherwise `WriteContinuous()` returns `invalidParameter`. `WriteContinuous()` needs a hardware trigger, a timer or an external line, in `triggerSource`. The software trigger, which is the default when `triggerSource` is 0, is not used for continuous output. The port pages are [F4](Port/STM32/F4/DacAdapterF4.md), [G0](Port/STM32/G0/DacAdapterG0.md) and [G4](Port/STM32/G4/DacAdapterG4.md). Two channels of one DAC instance, written as one unit with one DMA, are a [DacPairAdapter](DacPairAdapter.md).
