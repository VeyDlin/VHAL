# GPIOAdapterF1

The [GPIO adapter](../../../GPIOAdapter.md) on the STM32F1 GPIO ports (GPIOA to GPIOG, as the part has them).

Header: `#include <Adapter/Port/STM32/F1/GPIOAdapterF1.h>`

Class: `GPIOAdapterF1`. Alias: `AGPIO`. The constructor takes the port (`GPIOA`, ...) and the pin number.

## What the BSP must do

- The port clock is enabled by the adapter, on APB2 (`RCC_APB2ENR` IOPxEN). The AFIO clock is enabled by the adapter when a pin takes an EXTI line.
- The NVIC is the BSP's job. The EXTI vectors are shared by line groups: `EXTI0`, `EXTI1`, `EXTI2`, `EXTI3`, `EXTI4`, `EXTI9_5` and `EXTI15_10`. Forward each one to `IrqHandler()` of the adapters on its lines. `IrqHandler()` serves only the line of its own pin, so a shared vector may call every adapter of its group.
- The mode, speed and pull of each pin are written by the adapter (CRL and CRH, RM0008 sections 9.2.1 and 9.2.2). There is no alternate-function table: see Not supported.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Writes CRL or CRH through `LL_GPIO_Init` for the normal, alternate and analog modes. The interrupt and event modes set the pin to input and route its EXTI line (see below). |
| `Set()`, `Reset()`, `SetState()`, `GetState()`, `Toggle()`, `Wait()` | As the base class. |
| `AlternateInit()`, `AlternateOpenDrainInit()` | Push-pull or open-drain alternate function on the pin. The `alternate` field must be zero. |
| `AnalogInit()` | Analog mode, for ADC and DAC pins. |
| `IrqHandler()` | Serves the pin's EXTI line only when the line is unmasked and owned by this port, and the pin is in an interrupt mode. |

### Modes and the registers they write

| Mode | CRx mode | Output type | Pull |
|------|----------|-------------|------|
| `Input` | input with pull, or floating when `Pull` is `None` | (none) | ODR, from `Pull` |
| `Output` | output | push-pull | none |
| `OpenDrain` | output | open-drain | none |
| `Alternate` | alternate | push-pull | none |
| `AlternateOpenDrain` | alternate | open-drain | none |
| `Analog` | analog | (none) | none |
| `InterruptRising`, `InterruptFalling`, `InterruptRisingFalling` | as `Input` | (none) | as `Input` |
| `EventRising`, `EventFalling`, `EventRisingFalling` | as `Input` | (none) | as `Input` |

An input with `Pull::None` is floating (CNF 01). An input with `Pull::Up` or `Pull::Down` is CNF 10 with the pull in ODR, because the F1 has no no-pull setting in that mode. `Speed::Low`, `Medium`, `High` and `VeryHigh` select 2, 10 and 50 MHz. The F1 has no faster setting, so `VeryHigh` is the 50 MHz setting.

### Interrupt and event modes

The line is routed through `AFIO_EXTICR`. The port index of the pin goes into the four-bit field of its line (RM0008, section 9.4.3 and Figure 21). The edges come from the mode, and the interrupt mask (`EXTI_IMR`) or the event mask (`EXTI_EMR`) is set for the mode. A line that another port owns and that is in use is refused with `notAvailable`. Leaving an interrupt or event mode releases the line, and drops its edges and pending bits.

## Not supported

- Alternate-function numbers. The F1 has none: `alternate` other than zero returns `invalidParameter`, and nothing is written. Remap the peripheral's pins with its AFIO remap before using its pins here, as the peripheral's adapter does.
- Speeds above 50 MHz.
- The GPIO lock sequence (`LCKR`). The adapter does not lock a pin.
