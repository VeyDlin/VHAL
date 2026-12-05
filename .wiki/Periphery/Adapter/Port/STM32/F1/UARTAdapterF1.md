# UARTAdapterF1

The [UART adapter](../../../UARTAdapter.md) on the STM32F1 USART1, USART2 and USART3, in asynchronous mode.

Header: `#include <Adapter/Port/STM32/F1/UARTAdapterF1.h>`

Class: `UARTAdapterF1`. Alias: `AUART`. The constructor takes the peripheral handle (`USART1`, `USART2`, `USART3`). The class derives from `UARTAdapterUsart` (`Adapter/Port/STM32/Common/UARTAdapterUsart.h`), which the F4 adapter also derives from: the frame, the waits and the interrupts are one implementation.

## What the BSP must do

- Enable the instance clock before `SetParameters()`. USART1 is on APB2; USART2 and USART3 are on APB1.
- Set the AFIO remap of the pins it uses, before the pins are configured. The default pins are USART1 PA9 (TX) and PA10 (RX), USART2 PA2 and PA3, and USART3 PB10 and PB11. USART1 is also on PB6 and PB7 with `USART1_REMAP`, and USART2 and USART3 have their own remaps (RM0008, section 9.3, AFIO_MAPR).
- Configure the pins with the GPIO adapter's `AlternateInit()` (push-pull) or `AlternateOpenDrainInit()`, with `alternate` zero. The F1 has no alternate-function number.
- Forward `USARTx_IRQn` to `IrqHandler()`.

## What works

The methods are those of the shared USART adapter: `SetParameters()`, the blocking `Write`, `WriteArray`, `Read`, `ReadArray`, the asynchronous `WriteArrayAsync` and `ReadArrayAsync`, the continuous receive, the aborts, and the error callback. The frame rules are the F4 ones:

- 8 data bits without parity, and 8 data bits with parity, give a 9-bit word (`M` set), and the parity bit is left out of the data.
- 7 data bits with parity give an 8-bit word, and the parity bit is masked off.
- 7 data bits without parity has no word on the F1 and returns `notSupported`, with no register written.

## Not supported

- 8x oversampling. The F1 USART has no OVER8 bit (RM0008, CR1 bit 15 is reserved). `SetParameters()` returns `notSupported` for `OverSampling::B8`, with no register written.
- Synchronous mode, LIN, smartcard, IrDA and half-duplex mode, which the adapter does not configure.
- Continuous transmit: `SetContinuousAsyncTxMode(true)` returns `notSupported`, as on the F4.
