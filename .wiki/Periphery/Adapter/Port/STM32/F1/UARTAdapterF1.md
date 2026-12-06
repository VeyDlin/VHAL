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

## Deinitialization

`Deinitialization()` ends the transfers and the interrupts of the USART, then resets its own instance through `LL_USART_DeInit()`, which pulses only this USART's RCC reset bit (APB2 for USART1, APB1 for USART2 and USART3). The clock, the pins and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`. A failed reset returns `error`, and the port stays initialized. The destructor turns an initialized port off.

## Not supported

- 8x oversampling. The F1 USART has no OVER8 bit (RM0008, CR1 bit 15 is reserved). `SetParameters()` returns `notSupported` for `OverSampling::B8`, with no register written.
- Synchronous mode, LIN, smartcard, IrDA and half-duplex mode, which the adapter does not configure.
- Continuous transmit: `SetContinuousAsyncTxMode(true)` returns `notSupported`, as on the F4.

## Errata

The numbers are those of each sheet's table of contents: ES096 Rev 15 (medium density, the reference set), ES0340 Rev 17 (high density) and ES022 Rev 11 (connectivity line, saved as `es0119.txt`). The receiver's parity flag is handled as the erratum allows: the adapter clears PE with the data read, as the errata's workaround describes, so a parity error can be reported again.

- Parity flag set again after a software clear (ES096 2.9.1, ES0340 2.10.1): if PE is cleared before the middle of the stop bit, it is set again, so one parity error can raise the interrupt more than once. The adapter clears PE with the data read and does not wait for RXNE first, so this can happen.
- Idle frame not detected with a fast transmitter (ES096 2.9.2, ES0340 2.10.2, ES022 2.9.2): no workaround. The adapter does not use the IDLE flag.
- PE cleared by a data write in full duplex (ES096 2.9.3, ES0340 2.10.3, ES022 2.9.3): a transmit can clear PE. Check PE after the reception and before the next transmit.
- Mute mode with address-mark detection (ES096 2.9.4, ES0340 2.10.4, ES022 2.9.4): not reached. The adapter has no mute mode.
- Break frame sent regardless of nCTS (ES096 2.9.5, ES0340 2.10.5, ES022 2.9.5): not reached. The adapter has no break transmit.
- nRTS driven low after a protocol violation (ES096 2.9.6, ES0340 2.11, ES022 2.9.6; the high-density sheet has the item under 2.11 in its body text and not in its table of contents): with RTS flow control (`FlowControl::Rts` or `RtsCts`), if the other device sends a new frame before the previous one is read (a protocol violation), nRTS goes low at the end of the new frame, and the sender sees the USART as ready when it is not. The adapter does not change this. The workaround is for the BSP to hold nRTS high in software while the USART is not ready, or to read every frame by DMA. Without a protocol violation by the other device, the RTS flow control works as intended.
- USART TX pin used as an input (ES0340 2.3.13, ES022 2.3.6): see `GPIOAdapterF1.md`.
