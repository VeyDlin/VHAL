# GPIOAdapter

Abstract adapter for GPIO (General Purpose I/O) pins. Supports input, output, open-drain, alternate function, analog, interrupt, and event modes. Provides logic inversion, chainable API, and static helper methods for pin initialization.

Header: `#include <Adapter/GPIOAdapter.h>`

## Template Parameter

```cpp
template<typename PortType = void>
class GPIOAdapter : public IAdapter;
```

`PortType` — platform GPIO port type (e.g., `GPIO_TypeDef` on STM32). Use `void` for platforms without port registers (ESP32).

The `hasPort` constant (`!std::is_void_v<PortType>`) controls port-dependent constructors and methods at compile time.

## Parameters

```cpp
struct Parameters {
    Mode mode = Mode::Input;
    Pull pull = Pull::None;
    Speed speed = Speed::Low;
};
```

| Field | Options | Default | Description |
|-------|---------|---------|-------------|
| `mode` | `Input`, `Output`, `OpenDrain`, `InterruptRising/Falling/RisingFalling`, `EventRising/Falling/RisingFalling`, `Alternate`, `AlternateOpenDrain`, `Analog` | `Input` | Pin function |
| `pull` | `Up`, `Down`, `None` | `None` | Internal pull resistor |
| `speed` | `Low`, `Medium`, `High`, `VeryHigh` | `Low` | Output slew rate |

## Helper Structs

```cpp
struct AlternateParameters {
    PortType *port;
    uint8 pin;
    uint8 alternate = 0;
    Pull pull = Pull::None;
    Speed speed = Speed::Low;
};

struct AnalogParameters {
    PortType *port;
    uint8 pin;
    Pull pull = Pull::None;
};

struct IO {
    PortType *port;
    uint8 pin;
};
```

## Constructors

```cpp
GPIOAdapter(PortType *gpioPort, uint8 gpioPin, bool gpioInversion = false);
GPIOAdapter(IO &io);
GPIOAdapter(uint8 gpioPin, bool gpioInversion = false); // only when PortType = void
```

## Output API

| Method | Return | Description |
|--------|--------|-------------|
| `SetState(bool state)` | `GPIOAdapter&` | Set pin level (respects inversion) |
| `Set()` | `GPIOAdapter&` | Set pin high (logical) |
| `Reset()` | `GPIOAdapter&` | Set pin low (logical) |
| `Toggle()` | `GPIOAdapter&` | Toggle pin state |
| `operator=(bool state)` | `void` | Assign state directly |

## Input API

| Method | Return | Description |
|--------|--------|-------------|
| `GetState()` | `bool` | Read pin level (respects inversion) |
| `GetByteState(uint8 offset)` | `uint8` | Read pin as bit at given offset |
| `Wait(bool state)` | `GPIOAdapter&` | Busy-wait until pin matches state |

## Configuration & Control

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply pin configuration |
| `SetAlternate(uint8 val)` | `GPIOAdapter&` | Set alternate function number |
| `SetInversion(bool val)` | `void` | Set logic inversion |
| `IsInversion()` | `bool` | Get inversion state |
| `GetPin()` | `uint32` | Get pin bitmask |
| `GetPort()` | `PortType*` | Get port pointer (only if `hasPort`) |
| `IrqHandler()` | `void` | Call from the EXTI vector of the pin. On STM32, see [STM32 Ports](#stm32-ports) for the shared vectors |

## Static Init Helpers

These methods configure a temporary GPIO for a peripheral's alternate function:

```cpp
// Standard alternate (push-pull)
AGPIO::AlternateInit({ GPIOA, 9, 1, AGPIO::Pull::Up, AGPIO::Speed::VeryHigh });

// Open-drain alternate (for I2C)
AGPIO::AlternateOpenDrainInit({ GPIOB, 6, 6, AGPIO::Pull::Up, AGPIO::Speed::VeryHigh });

// Analog (for ADC/DAC)
AGPIO::AnalogInit({ GPIOA, 0 });
```

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onInterrupt` | `Callback::Function<void(bool state)>` | Called on pin interrupt (passes current state) |
| `interruptPeripheryInitialization` | `Callback::Function<ResultStatus()>` | Custom interrupt initialization |
| `eventPeripheryInitialization` | `Callback::Function<ResultStatus()>` | Custom event initialization |

Replace `onInterrupt` while its interrupt may run with its setter: `SetOnInterrupt(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

## ESP32 Port

`AGPIO` is `GPIOAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/GPIOAdapterESP.h`). `PortType` is `void`, so the pin is given as a number:

```cpp
AGPIO(uint8 gpioPin, bool gpioInversion = false);
```

- `Output` and `OpenDrain` keep the input enabled, so `GetState()` returns the real pad level. `Toggle()` flips the last value written with `Set`/`Reset`/`SetState`, not the pad reading.
- `Mode::Alternate`, `Mode::AlternateOpenDrain` and the `Mode::Event*` modes return `ResultStatus::notSupported`.
- The three interrupt modes (`InterruptRising`, `InterruptFalling`, `InterruptRisingFalling`) register a handler through the shared ESP-IDF GPIO ISR service, which is installed on first use. `onInterrupt` runs in interrupt context.
- `interruptPeripheryInitialization` is optional on ESP32. When it is not set, initialization succeeds without calling it.
- A copied `AGPIO` does not take over the interrupt handler of the original. The copy starts without an attached interrupt; assignment detaches the interrupt of the target before copying.
- `Deinitialization()` calls `gpio_reset_pin()` for this pin only, which the ESP-IDF header documents as the GPIO function with input and output disabled, the interrupt off and the pull-up on. So a pin released this way floats up, not down. The call also clears the system reservation of the pin (`esp_gpio_revoke()`), so release only a pin the application owns. It then detaches the pin's interrupt handler. The ISR service stays installed, because other pins may use it. A failed reset returns `error` and changes nothing.
- The destructor detaches the interrupt handler only and leaves the pin configured, so a temporary `AGPIO` keeps its pin's mode. Call `Deinitialization()` to give the pin back.

Button interrupt:

```cpp
AGPIO button(0);

button.SetParameters({
    .mode = AGPIO::Mode::InterruptFalling,
    .pull = AGPIO::Pull::Up
});

button.onInterrupt = [](bool state) {
    // Interrupt context: keep the handler short and non-blocking
};
```

## STM32 Ports

`AGPIO` is `GPIOAdapterF4`, `GPIOAdapterG0` or `GPIOAdapterG4`, with `PortType` = `GPIO_TypeDef`.

Interrupt and event modes configure the EXTI line of the pin in `SetParameters()`:

- Port selection: `SYSCFG_EXTICR` on F4 and G4. The adapter enables the SYSCFG clock for it. On G0 the selection is in `EXTI_EXTICR`, which needs no clock.
- Edges from the mode: the rising edge for `InterruptRising`, `InterruptRisingFalling`, `EventRising` and `EventRisingFalling`; the falling edge for `InterruptFalling`, `InterruptRisingFalling`, `EventFalling` and `EventRisingFalling`. The other edge is disabled.
- Mask: an interrupt mode unmasks the interrupt, an event mode unmasks the event. The other mask stays off.
- The pending bit of the line is cleared before the line is enabled.
- One line, one port: an interrupt or event mode returns `notAvailable` when another port already uses the line. The pin is not changed in that case.
- Release: a pin that owns its line and moves to any other mode (normal, alternate or analog) clears the interrupt and event masks, the edge enables and the pending bit of the line. A pin on a line owned by another port leaves it alone.
- The adapter never touches the NVIC. An interrupt mode requires `interruptPeripheryInitialization` (which enables the NVIC line). An event mode requires `eventPeripheryInitialization`.

`IrqHandler()` on STM32 serves only the line of this pin. It returns without touching anything when the pin does not own the line or the line is masked in EXTI_IMR; a masked line keeps its pending bit, and `SetParameters()` clears that bit before it unmasks the line, so an edge from before that is never served. It returns without a call when the line is not pending. Otherwise it clears the pending bit (G0 keeps rising and falling pending bits apart, and both are cleared), so an unmasked line of this pin never keeps the vector firing. It calls `onInterrupt` with the pin state only while the pin is in an interrupt mode; in any other mode the bit is cleared and no call is made. On ESP32 and ENS001 the base handler calls `onInterrupt` only while the pin is in an interrupt mode.

Shared vectors: on F4 and G4 the lines 5 to 9 and 10 to 15 share `EXTI9_5_IRQn` and `EXTI15_10_IRQn`; on G0 the lines 4 to 15 share `EXTI4_15_IRQn`. The application's handler for such a vector calls `IrqHandler()` of every GPIO adapter on it. Each adapter serves its own line only, so a call for another line does nothing.

A pin in an event mode raises no interrupt, so its `IrqHandler()` is not needed.

### Deinitialization on F4

`Deinitialization()` releases the EXTI line of the pin only when this port owns it, then sets the pin to analog with no pull. It does not call `LL_GPIO_DeInit()`, which resets the whole port. There is no destructor: a temporary port built by `AlternateInit()`, `AlternateOpenDrainInit()` or `AnalogInit()` leaves its pin configured after the call, and a local port that goes out of scope does the same.

### Deinitialization on G0

`Deinitialization()` releases the EXTI line of the pin when this port owns it, then puts the pin back to analog input with no pull and push-pull output. It does not call `LL_GPIO_DeInit`, which would reset every pin of the port. The other pins of the port and the other ports are not touched.

The adapter has no destructor that calls `Deinitialization()`. A pin's mode belongs to the pin, not to the object: `AlternateInit()`, `AlternateOpenDrainInit()` and `AnalogInit()` build a temporary adapter, configure the pin and let it go out of scope, and the pin must stay configured. Call `Deinitialization()` explicitly to turn a pin off.

## Deinitialization on ENS 001

`Deinitialization()` makes the pin an input with no pull: it clears the output enable and the pulls and open-drain bit, and sets the input enable. It clears the pin's own EXTI line: the mask (`IMR`, `EMR`), the edge selections (`RTSR`, `FTSR`) and the pending flags. Only the bits of this pin change, so the other pins keep their bits in every register.

It does not change the alternate function select (`ALTFL`, `ALTFH`) or the analog enable (`ANAEN`). The ENS sources do not document which ALTF value selects plain GPIO, so the call leaves the pin's function as it was. A pin that was analog or alternate keeps that function after the call. A later `SetParameters()` in a digital mode does not clear the analog enable or the alternate function either, which is a known limitation of the ENS 001 `Initialization()`. The adapter has no destructor that calls `Deinitialization()`: a temporary adapter from `AlternateInit()` or `AnalogInit()` leaves its pin configured.

## BSP Configuration Example

```cpp
// BSP.h
class BSP {
public:
    static AGPIO ledPin;
    static AGPIO buttonPin;
};

// BSP.cpp
AGPIO BSP::ledPin = { GPIOC, 6, true };      // inverted (active low)
AGPIO BSP::buttonPin = { GPIOA, 0, false };
```

## Usage Example

```cpp
// Configure LED
BSP::ledPin.SetParameters({
    .mode = AGPIO::Mode::Output,
    .pull = AGPIO::Pull::None,
    .speed = AGPIO::Speed::Medium
});

// Chainable API
BSP::ledPin.Set().Wait(true).Reset();

// Interrupt button
BSP::buttonPin.SetParameters({
    .mode = AGPIO::Mode::InterruptFalling,
    .pull = AGPIO::Pull::Up
});

BSP::buttonPin.onInterrupt = [](bool state) {
    BSP::ledPin.Toggle();
};
```
