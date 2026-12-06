# IAdapter

Base interface for all VHAL hardware adapters. Every peripheral adapter (UART, SPI, GPIO, etc.) inherits from `IAdapter` to get a unified initialization lifecycle.

Header: `#include <Adapter/IAdapter.h>`

## Initialization Lifecycle

When an adapter's `SetParameters()` is called, the following sequence runs:

1. `BeforeInitialization()` — calls `beforePeripheryInitialization` callback if set
2. `Initialization()` — pure virtual, implemented by each platform adapter (register-level init)
3. `AfterInitialization()` — calls `afterPeripheryInitialization` callback if set

## Deinitialization Lifecycle

`Deinitialization()` turns the peripheral off. Each port overrides it and runs, in this order:

1. `BeforeDeinitialization()` — calls `beforePeripheryDeinitialization` callback if set. A non-`ok` status is returned and nothing else is done
2. The port's own part — ends any transfer, turns off the peripheral's registers, interrupts and DMA that the adapter owns
3. `AfterDeinitialization()` — calls `afterPeripheryDeinitialization` callback if set. Its status is returned

After a successful `Deinitialization()`, every operation of the adapter returns `noInit` until the next successful `SetParameters()`. The base class returns `notSupported`, so an adapter whose port has not done its part says so.

The state is kept in `IAdapter`. `peripheryState` is `notInitialized` at first, `initialized` after a successful `SetParameters()`, and `deinitialized` after the port's part of `Deinitialization()` succeeds. The port sets `deinitialized` before `AfterDeinitialization()` runs, so a failing after-hook does not undo it. Only a deinitialized adapter refuses: before the first `SetParameters()` every operation behaves as before, so a user who never calls `Deinitialization()` sees no change.

Every operation of a contract that returns a status and is written in the contract header checks the state first and returns `noInit` when it is `deinitialized`. Operations that return `void`, `bool` or a number, such as GPIO `Set()` and `Reset()`, do not check, because they are hot paths. `SetParameters()` never refuses: it is how the adapter comes back. Getters and cached setters such as `GetParameters()` and `SetTimeout()` do not check either. A port that overrides a checked operation carries the same check in its override.

A destructor calls `Deinitialization()` only when the state is `initialized`. A never-initialized adapter may have no instance handle to turn off.

An adapter never touches a resource that other users share: a clock enable bit, a reset bit, or an interrupt line used by another peripheral. Only the BSP knows who else uses them, so it turns them off in `afterPeripheryDeinitialization`. The library keeps no user counts.

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `beforePeripheryInitialization` | `std::function<ResultStatus()>` | Called before hardware registers are configured. Use this to enable clocks, configure GPIO alternate functions, and set up NVIC interrupts |
| `afterPeripheryInitialization` | `std::function<ResultStatus()>` | Called after hardware initialization completes. Use this for post-init configuration |
| `beforePeripheryDeinitialization` | `std::function<ResultStatus()>` | Called before the port turns the peripheral off. A non-`ok` status stops the call |
| `afterPeripheryDeinitialization` | `std::function<ResultStatus()>` | Called after the peripheral is off. Use it to turn off the clock, pins and NVIC lines the BSP enabled, as ST HAL's `HAL_xxx_MspDeInit` does |

## Changing a callback while its interrupt may run

A callback that an interrupt can call has a setter named `Set` plus the field name, for example `SetOnInterrupt(handler)`. The field stays public, so code that assigns it still compiles. Each adapter page that has setters lists them.

Use the setter to replace a callback while its interrupt may run:

- The setter holds interrupts off for one move of the new callable into the field. The field is written only inside that section.
- The replaced callable is destroyed after the section is left, so its destructor does not run with interrupts off.
- A plain assignment to the field is safe only while the interrupt cannot fire, for example before the interrupt is enabled.
- Do not replace a callback from an interrupt of higher priority than the one that calls it. The replaced callable may be running in the lower-priority handler, and destroying it there is not safe.
- Call a setter from thread context, not from an interrupt. The replaced callable is destroyed in the caller's context, after the section is left, so a heap-backed callable is freed there.
- A callback must not replace itself. A handler that calls its own setter, for example `SetOnTransferComplete(nullptr)` to disarm itself, destroys the closure it is still running in. Set a flag in the handler instead, and clear the callback from thread context.
- A setter may be called inside a critical section that is already open. The sections nest.
- On ESP32 the section masks interrupts on the calling core only. A callback whose interrupt runs on the other core may be swapped only while that interrupt cannot fire, or from the core that installed the driver.

Callbacks that run only in a thread have no setter. These are the `beforePeripheryInitialization`, `afterPeripheryInitialization`, `beforePeripheryDeinitialization` and `afterPeripheryDeinitialization` hooks, the `interruptPeripheryInitialization` and `eventPeripheryInitialization` hooks, and the I2C mutex hook.

## BSP Configuration Example

The `beforePeripheryInitialization` callback is the primary mechanism for BSP (Board Support Package) integration. It runs automatically when the adapter initializes, so you configure clocks, pins, and interrupts once:

```cpp
// BSP.cpp
void BSP::InitAdapterPeripheryEvents() {
    consoleSerial.beforePeripheryInitialization = []() {
        // 1. Enable peripheral clock
        LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_USART1);

        // 2. Configure GPIO for UART (TX = PA9, RX = PA10, AF1)
        AGPIO::AlternateInit({ GPIOA, 9,  1, AGPIO::Pull::Up, AGPIO::Speed::VeryHigh });
        AGPIO::AlternateInit({ GPIOA, 10, 1, AGPIO::Pull::Up, AGPIO::Speed::VeryHigh });

        // 3. Enable interrupt
        NVIC_SetPriority(USART1_IRQn, 0);
        NVIC_EnableIRQ(USART1_IRQn);

        return ResultStatus::ok;
    };
}
```

## BSP Deinitialization Example

The BSP turns off what it attached to the peripheral: the interrupt line, the pins and the clock. The adapter has already turned off the peripheral itself when this hook runs:

```cpp
// BSP.cpp
void BSP::InitAdapterPeripheryEvents() {
    consoleSerial.afterPeripheryDeinitialization = []() {
        // The peripheral is off. Turn off its interrupt line and give the pins back to GPIO
        NVIC_DisableIRQ(USART1_IRQn);
        AGPIO::AnalogInit({ GPIOA, 9 });  // TX
        AGPIO::AnalogInit({ GPIOA, 10 }); // RX

        // Turn off the bus clock of USART1 last, as the last user of it

        return ResultStatus::ok;
    };
}
```

## Creating a Custom Adapter

All platform adapters must implement the pure virtual `Initialization()` method:

```cpp
template<typename HandleType>
class MyPeripheralAdapter : public IAdapter {
protected:
    ResultStatus Initialization() override {
        auto status = BeforeInitialization();
        if (status != ResultStatus::ok) return status;

        // Platform-specific register configuration here

        return AfterInitialization();
    }
};
```
