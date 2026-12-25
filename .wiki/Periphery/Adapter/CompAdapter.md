# CompAdapter

Abstract adapter for analog comparator peripherals. Compares two analog inputs and produces a digital output. Supports configurable hysteresis, output blanking, polarity inversion, and interrupt/event trigger modes.

On STM32 the port needs the SYSCFG clock: `Initialization()` and `Enable()` return `notReady` while it is off. The chip-specific rules are on the port pages: [G0](Port/STM32/G0/CompAdapterG0.md) (the class does not exist on chips without COMP1) and [G4](Port/STM32/G4/CompAdapterG4.md).

Header: `#include <Adapter/CompAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class CompAdapter : public IAdapter;
```

## Option Types

| Type | Base | Description |
|------|------|-------------|
| `InputPlusOption` | `IOption<uint32>` | Non-inverting input source |
| `InputMinusOption` | `IOption<uint32>` | Inverting input source |
| `InputHysteresisOption` | `IOption<uint32>` | Hysteresis level |
| `OutputBlankingSourceOption` | `IOption<uint32>` | Output blanking timer source |

## Parameters

```cpp
struct Parameters {
    InputPlusOption inputPlus = {};
    InputMinusOption inputMinus = {};
    InputHysteresisOption inputHysteresis = {};
    OutputBlankingSourceOption outputBlankingSource = {};
    OutputPolarity outputPolarity = OutputPolarity::NotInverted;
    TriggerMode triggerMode = TriggerMode::None;
};
```

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `OutputPolarity` | `NotInverted`, `Inverted` | Comparator output polarity |
| `TriggerMode` | `None`, `InterruptRising`, `InterruptFalling`, `InterruptRisingFalling`, `EventRising`, `EventFalling`, `EventRisingFalling` | Trigger on output transitions |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply configuration and enable comparator. Returns the status of `Initialization()`, or of `Enable()` when the initialization is `ok` |
| `GetOutputLevel()` | `bool` | Read current output level |
| `Enable()` | `ResultStatus` | Enable comparator |
| `Disable()` | `ResultStatus` | Disable comparator |
| `SetInputPlus(InputPlusOption)` | `ResultStatus` | Change non-inverting input |
| `SetInputMinus(InputMinusOption)` | `ResultStatus` | Change inverting input |
| `SetInputHysteresis(InputHysteresisOption)` | `ResultStatus` | Change hysteresis |
| `SetOutputPolarity(OutputPolarity)` | `ResultStatus` | Change output polarity |
| `SetOutputBlankingSource(OutputBlankingSourceOption)` | `ResultStatus` | Change blanking source |
| `SetTriggerMode(TriggerMode)` | `ResultStatus` | Change trigger mode |
| `IrqHandler()` | `void` | Call from comparator IRQ |

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onInterrupt` | `Callback::Function<void(bool outputLevel)>` | Called on trigger event with current output level |

Replace a callback while its interrupt may run with its setter: `SetOnInterrupt(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

`onInterrupt` runs only for an interrupt trigger mode that the adapter has accepted. The ENS001 device header defines no interrupt-enable field for the comparator control register, so a software flag gates the callback. `SetTriggerMode()` on ENS001 accepts only `None`, so the flag stays false and `onInterrupt` does not run on that port.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static AComp comp1;
};

// Bsp.cpp
AComp Bsp::comp1 = { COMP1 };

void Bsp::InitAdapterPeripheryEvents() {
    comp1.beforePeripheryInitialization = []() {
        // Configure analog input pins
        AGpio::AnalogInit({ GPIOA, 1 }); // COMP1_INP
        AGpio::AnalogInit({ GPIOA, 0 }); // COMP1_INM

        NVIC_SetPriority(COMP_IRQn, 2);
        NVIC_EnableIRQ(COMP_IRQn);

        return ResultStatus::ok;
    };
}

// DeviceIrq.cpp
void COMP_IRQHandler() {
    Bsp::comp1.IrqHandler();
}
```

## Deinitialization on ENS 001

`Deinitialization()` clears the enable bit and the input and VREF selections of the comparator's own `COMPx_CTRL` (bits 6 to 0). `COMP_REF_EN` (bit 7 of `COMP0_CTRL`) is shared by both comparators, so it keeps its value, and so does the read-only output level (bit 8). The device header names no reset bit for the block, and the clock gate stays on, because the BSP owns the clock. A failing before-hook changes nothing. After a successful call, every operation that returns a status returns `noInit` until the next `SetParameters()`, which enables the comparator again. The destructor turns an initialized comparator off.

## Usage Example

```cpp
Bsp::comp1.SetParameters({
    .inputPlus = AComp::InputPlus::PA1,
    .inputMinus = AComp::InputMinus::InternalRef,
    .inputHysteresis = AComp::Hysteresis::Medium,
    .triggerMode = AComp::TriggerMode::InterruptRisingFalling
});

Bsp::comp1.onInterrupt = [](bool level) {
    if (level) {
        // Input crossed above reference
    }
};
```
