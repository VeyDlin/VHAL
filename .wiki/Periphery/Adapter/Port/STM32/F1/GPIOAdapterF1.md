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

The line is routed through `AFIO_EXTICR`. The port index of the pin goes into the four-bit field of its line (RM0008, section 9.4.3, and Figure 21 in section 10.2). The edges come from the mode, and the interrupt mask (`EXTI_IMR`) or the event mask (`EXTI_EMR`) is set for the mode. A line that another port owns and that is in use is refused with `notAvailable`. Leaving an interrupt or event mode releases the line, and drops its edges and pending bits.

## Deinitialization

`Deinitialization()` releases the EXTI line of the pin only when this port owns it, then sets the pin's CNF and MODE bits in CRL or CRH to analog mode, the reset state of a pin. It does not call `LL_GPIO_DeInit()`, which resets the whole port's APB2 clock. The pull is not written: an analog pin has no pull, and the ODR bit of the pin keeps its value. The clock and the NVIC lines stay with the BSP's `afterPeripheryDeinitialization`.

There is no destructor that calls `Deinitialization()`. A pin's mode belongs to the pin, not to the object: `AlternateInit()`, `AlternateOpenDrainInit()` and `AnalogInit()` build a temporary adapter that leaves its pin configured after the call.

## Not supported

- Alternate-function numbers. The F1 has none: `alternate` other than zero returns `invalidParameter`, and nothing is written. Remap the peripheral's pins with its AFIO remap before using its pins here, as the peripheral's adapter does.
- Speeds above 50 MHz.
- The GPIO lock sequence (`LCKR`). The adapter does not lock a pin.

## Errata

The adapter writes pin modes only. It cannot see the AFIO remaps, the clocks of the other peripherals or the bus of a pin's alternate function, so each conflict below is a BSP duty. The numbers are those of each sheet's table of contents: ES096 Rev 15 (medium density), ES0340 Rev 17 (high density, STM32F103xE) and ES022 Rev 11 (connectivity line, saved as `es0119.txt`).

- USART1_RTS and CAN_TX (ES096 2.3.1, ES0340 2.3.1): with USART1 clocked, CAN not clocked and PA12 an alternate-function output, PA12 stays at 1. Remap CAN with CAN_REMAP "01" when CAN is not used, or use another remap, before USART1_RTS is used.
- SPI and USART in synchronous mode (ES096 2.3.2 to 2.3.5, ES0340 2.3.2 to 2.3.5, ES022 2.3.1 to 2.3.4): the USART clock of USART2 or USART3 cannot be used while an SPI is a slave on the same pin, and the master case needs SSOE set. The adapters here do not configure synchronous mode.
- I2C2 with SPI2 and USART3 (ES096 2.3.6): the SMBA pin of I2C2 is shared with SPI2_NSS and USART3_CK. Do not clock I2C2 with SPI2 or USART3 unless the erratum's conditions do not hold.
- USARTx_TX as an input only (ES096 2.3.9, ES0340 2.3.13, ES022 2.3.6): with TE clear, the TX pin of a receive-only USART drives 1, so the pin cannot be used for another alternate function. Use the pin as an input only.
- High density only (ES0340 2.3.6 to 2.3.12, STM32F103xE): SDIO with TIM8_CH4, TIM3_CH4 remapped to PC6 to PC9, USART3 remapped to PD8 with UART4, FSMC with TIM4_CH2 and I2C1 (PB8/PB9 remap), FSMC with USART2 remapped (PD4, PD5, PD7), FSMC with USART3 and TIM1 remapped (PD8, PD10, PE11 to PE14). The conflicts are between the alternate-function output of one pin and the SDIO or FSMC signal of another. Do not use the pins in conflict together.
- I2S2 with USART3 in synchronous mode (ES0340 2.3.12, ES022 2.3.5): with I2S2 used before, PB12 conflicts with USART3_CK even when the I2S2 clock is off. To use USART3 synchronously, disable the I2S2 clock, then reset SPI2 by software.
