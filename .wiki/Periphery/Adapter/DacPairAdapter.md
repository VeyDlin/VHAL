# DacPairAdapter

Abstract adapter for the two channels of one DAC instance, used as one unit. A value for each channel is written with one call, and one DMA carries the words of both channels. The STM32G4 port is `DacPairAdapterG4`; its rules are in the [G4 port](#g4-port) section.

Header: `#include <Adapter/DacPairAdapter.h>`

## Template Parameters

```cpp
template<typename HandleType, typename DmaHandleType = void*>
class DacPairAdapter : public IAdapter;
```

The pair does not derive from `DacAdapter`. It shares no code with it.

## Parameters

```cpp
struct Channel {
    OutputBuffer outputBuffer = OutputBuffer::Enable;
    OutputConnection outputConnection = OutputConnection::External;
    OutputMode outputMode = OutputMode::Normal;
};

struct Parameters {
    Channel first;
    Channel second;
    TriggerSourceOption triggerSource;
};
```

`first` is channel 1 and `second` is channel 2. The defaults of each channel are the defaults of [DacAdapter](DacAdapter.md) `Parameters`. `triggerSource` is one value for both channels. It is platform-specific, as in `DacAdapter`, and software (0) is the default.

## Enums

| Enum | Values |
|------|--------|
| `OutputBuffer` | `Enable`, `Disable` |
| `OutputConnection` | `External`, `Internal` |
| `OutputMode` | `Normal`, `SampleHold` |
| `Error` | `None`, `DmaUnderrun` |

## Packing

`Pack(first, second)` returns the word of the dual holding register: `first` in bits 11:0 and `second` in bits 27:16. Each value is cut to 12 bits, so a value above 4095 does not reach the other channel.

| Call | Result |
|------|--------|
| `Pack(0xABC, 0x123)` | `0x01230ABC` |
| `Pack(0xFFFF, 0)` | `0x00000FFF` |

## API

| Method | Result |
|--------|--------|
| `SetParameters(Parameters)` | Initializes the pair. Enables both outputs only when the initialization returned `ok`. Returns `busy` while an output is enabled, otherwise the status of the initialization. |
| `SetDma(DmaHandleType*)` | Attaches the DMA of `WriteContinuous()`. |
| `SetOnError(handler)` | Replaces `onError` while its interrupt may run. |
| `Write(first, second)` | Writes both values with one write of the dual holding register. `noInit` before `SetParameters()` succeeded. |
| `WriteContinuous(words, count)` | Starts the DMA over `count` words. |
| `StopDma()` | Clears the triggers, the DMA request and the underrun interrupt in one write of the control register, then stops the DMA. The outputs stay enabled. |
| `Enable()` / `Disable()` | Sets or clears the output enables of both channels in one write. `Enable()` waits the startup time once, after the write. |
| `GetDataRegisterAddress()` | The address of the dual holding register, which the DMA writes to. |
| `IrqHandler()` | Called by the DAC interrupt. It reports a DMA underrun of channel 1 once, then clears the flag. |
| `Deinitialization()` | Turns both channels off. See below. |

`Write()` and `WriteContinuous()` need `SetParameters()` to have succeeded. Before that they return `noInit`.

## Continuous Output

`WriteContinuous(uint32* words, uint32 count)` starts the DMA. `count` is the number of 32-bit words, and at most 65535 per start, because the DMA counts its own items. Each word is one step of both channels, so the output rate of each channel is the trigger rate.

The adapter checks the attached DMA before it starts it:

| Check | Required value |
|-------|----------------|
| Request | `Dac1Channel1` on DAC1, `Dac3Channel1` on DAC3, `Dac4Channel1` on DAC4. Channel 1 only. |
| Direction | `MemoryToPeripheral` |
| Peripheral width | 32 bits |
| Memory width | 32 bits |
| Mode | circular (`circularMode`) |

A DMA that does not match is refused with `invalidParameter`, and the DAC is not started. A normal-mode DMA stops after one pass of the buffer, so it is refused too. A DAC instance that has no request in the table is refused with `invalidParameter`.

The order of the start is: the DMA starts, the underrun flag is cleared, the triggers and the DMA request of the pair are set in one write of the control register, then the underrun interrupt is enabled. The DMA starts before the request is set, so no request reaches the DAC before the DMA runs.

## Refused

| Call | Result |
|------|--------|
| `SetParameters()` on a DAC instance with one channel (DAC2 on STM32G414, G473, G474 and G484, see the G4 port) | `notSupported`, nothing is written |
| `SetParameters()` while an output is enabled | `busy`, nothing is written, the stored parameters stay |
| `SetParameters()` whose `beforePeripheryInitialization` returns an error | that error, and both output enables stay clear |
| `Write()`, `WriteContinuous()`, `StopDma()`, `Enable()`, `Disable()` before `SetParameters()` succeeded | `noInit`, nothing is written |
| `WriteContinuous()` with no DMA attached | `notAvailable` |
| `WriteContinuous()` with a DMA that does not match the table above | `invalidParameter`, the control register and the DMA counter are unchanged |
| `WriteContinuous()` while the DMA runs | `busy` (from the DMA adapter) |

## Errors

A DMA underrun on channel 1 calls `onError` with `Error::DmaUnderrun` once. The adapter clears the underrun flag after the call. Only channel 1 is checked, because only the DMA request of channel 1 is set.

## Deinitialization

`Deinitialization()` turns both channels off: their output enables, triggers, DMA requests and DMA underrun interrupts, in one write of the control register. `LL_DAC_DeInit()` is not called, because it resets both channels. The DMA is not stopped either: the DMA adapter owns it and stops it in its own `Deinitialization()`.

- `beforePeripheryDeinitialization` runs first. A non-`ok` status is returned with nothing changed.
- `afterPeripheryDeinitialization` runs last, after both channels are off and the state is `deinitialized`.
- After a successful call, `Write`, `Enable`, `Disable`, `WriteContinuous` and `StopDma` return `noInit` until the next `SetParameters()`.
- The destructor turns an initialized pair off.

## Sharing the DAC

The pair owns its DAC instance. A [DacAdapter](DacAdapter.md) on the same instance must not be used while the pair is initialized, for two reasons:

- A single-channel object on channel 2 runs `LL_DAC_Init()` for that channel, which writes the trigger field of channel 2 (`TSEL2`) only while channel 2 is disabled (`Drivers/HAL/Src/stm32g4xx_ll_dac.c` line 313). After `Disable()` or before `SetParameters()` of the pair, that call replaces the pair's trigger on channel 2 with the trigger of the single-channel object, with no error. While channel 2 is enabled, `LL_DAC_Init()` writes nothing and returns an error, which `DacAdapterG4` checks with `SystemAssert` (`DacAdapterG4.h` line 245).
- The underrun interrupt is one line for both channels. A single-channel object on channel 2 clears its own flag, DMAUDR2, after its callback, so the pair does not see it.

The rule is documented here and is not enforced by the adapter.

## G4 port

The port is `DacPairAdapterG4`, with the alias `ADacPair`. It is enabled by `#define VHAL_STM32_G4_DAC`, as `DacAdapterG4` is. The port's constructor takes the DAC instance: `ADacPair pair { DAC1 };`.

**DMA request.** The pair starts the DMA of channel 1 only, with the address of the dual register. This follows `HAL_DACEx_DualStart_DMA` in `Drivers/HAL/Src/stm32g4xx_hal_dac_ex.c`, lines 232 to 320: the address is `&hdac->Instance->DHR12RD` (line 290), and one DMA handle is started. Whether `DMAEN1` alone clocks both channels is not verified against RM0440, which is not in the worktree.

**Dual register.** `DHR12RD` holds the channel 1 value in bits 11:0 and the channel 2 value in bits 27:16 (`Drivers/CMSIS/Device/Include/stm32g474xx.h` lines 2909 to 2915). `LL_DAC_ConvertDualData12RightAligned()` writes the same register by `MODIFY_REG` (`Drivers/HAL/Inc/stm32g4xx_ll_dac.h` lines 2335 to 2341). The port writes `Pack()` to it in one store.

**DAC2.** On STM32G414, G473, G474 and G484, the HAL's `IS_DAC_CHANNEL` allows only channel 1 on DAC2 (`Drivers/HAL/Inc/stm32g4xx_hal_dac.h` lines 506 to 511). The pair refuses DAC2 with `notSupported` on those devices. On the other devices that list allows channel 2 on every DAC instance, so the pair accepts DAC2.

**Registers.** The output enables of both channels are written in one write of `CR` (`EN1` and `EN2`), followed by the startup delay of `LL_DAC_DELAY_STARTUP_VOLTAGE_SETTLING_US`. The triggers `TEN1`, `TEN2` and the request `DMAEN1` are written in one write.

**Trigger.** `Initialization()` calls `LL_DAC_Init()` for channel 1, then for channel 2, with the same trigger. The software trigger is used when `triggerSource` is 0. Continuous output needs a timer or an external line, as in `DacAdapter`.

**Settings of an enabled pair.** `LL_DAC_Init()` writes a channel's settings only while that channel is disabled (`Drivers/HAL/Src/stm32g4xx_ll_dac.c` line 313). For an enabled channel it writes nothing and returns an error (lines 384 to 388). So `SetParameters()` returns `busy` while either output is enabled, before any write. Call `Disable()` first.

## Usage Example

```cpp
// Bsp.cpp
ADacPair Bsp::dacPair { DAC1 };

// The DMA of the waveform: channel 1 of DMA1, the request of DAC1 channel 1, words on both sides, circular.
ADma dmaPair(DMA1, 1);
ADma::Parameters dmaParameters;
dmaParameters.peripheral = ADma::Peripheral::Dac1Channel1;
dmaParameters.direction = ADma::Direction::MemoryToPeripheral;
dmaParameters.addressMode = ADma::AddressMode::IncrementingToFixed;
dmaParameters.circularMode = true;
dmaParameters.dataWidth = ADma::DataWidth::B32;
dmaParameters.periphDataWidth = ADma::DataWidth::B32;
dmaPair.SetParameters(dmaParameters);

// One word per step: the first channel in bits 11:0 and the second in bits 27:16.
uint32 waveform[256];
for (uint32 step = 0; step < 256; step++) {
    uint16 first = static_cast<uint16>(step * 16);
    uint16 second = static_cast<uint16>(4095 - step * 16);
    waveform[step] = ADacPair::Pack(first, second);
}

Bsp::dacPair.SetDma(&dmaPair);
Bsp::dacPair.SetParameters({
    .first = {},
    .second = {},
    .triggerSource = ADacPair::TriggerSource::Timer6Trigger
});

// A timer 6 at the sample rate triggers each conversion. The application configures the timer.
Bsp::dacPair.WriteContinuous(waveform, 256);
```

`Write(first, second)` sets one step by hand, with the same packing: `Bsp::dacPair.Write(2048, 2048);`.
