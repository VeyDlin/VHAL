# CANAdapterF1

The [CAN adapter](../../../CANAdapter.md) on the STM32F1 bxCAN: classic CAN 2.0A and 2.0B. The controller is CAN1 on every F1 part that has CAN, and CAN2 on the connectivity line (STM32F107xC).

Header: `#include <Adapter/Port/STM32/F1/CANAdapterF1.h>`, enabled by `VHAL_STM32_F1_CAN` with `CAN1` defined.

Class: `CANAdapterF1`. Alias: `ACAN`. The constructor takes the controller handle (`CAN1` or `CAN2`) and the APB1 clock in hertz. The bit timing is computed from that clock.

Reference: RM0008 section 24 (bxCAN), 24.4 (operating modes), 24.7 (functional description), 24.8 (interrupts), 24.9 (registers, 24.9.4 filters). Section 9.1.11 (GPIO for the CAN pins) and section 9.4.2 (AFIO_MAPR, CAN_REMAP).

## What the BSP Must Do

- **Clock.** Enable the APB1 clock in `RCC->APB1ENR`: `RCC_APB1ENR_CAN1EN` for CAN1, and `RCC_APB1ENR_CAN2EN` for CAN2. CAN2 needs the CAN1 clock too, because the filter registers sit in the CAN1 block. The adapter checks these bits and returns `notReady` when one is off. It does not configure the clock tree.
- **APB1 frequency.** APB1 is limited to 36 MHz on the F1 (RM0008, the clock tree of chapter 7). Pass the APB1 frequency in hertz to the constructor. The adapter searches the bit timing for that clock.
- **Pins.** Select the pins with `AFIO_MAPR.CAN_REMAP` (RM0008 section 9.4.2):

| `CAN_REMAP` | RX | TX | Package |
|-------------|----|----|---------|
| `00` | PA11 | PA12 | all |
| `10` | PB8 | PB9 | not on the 36-pin package |
| `11` | PD0 | PD1 | see the package of the part |

  The RX pin is an input with pull-up. The TX pin is alternate function push-pull (RM0008 section 9.1.11, Table 28), at 50 MHz as the BSP chooses. The adapter writes neither AFIO nor GPIO.
- **NVIC.** Enable the four vectors of the controller and call `IrqHandler()` from each of them. The names depend on the part, because the F103 shares the CAN vectors with USB (RM0008 Table 63; the connectivity line is in Table 61):

| Part | TX | RX0 | RX1 | SCE |
|------|----|-----|-----|-----|
| STM32F103xB, STM32F103xE | `USB_HP_CAN1_TX_IRQn` (19) | `USB_LP_CAN1_RX0_IRQn` (20) | `CAN1_RX1_IRQn` (21) | `CAN1_SCE_IRQn` (22) |
| STM32F107xC (CAN1) | `CAN1_TX_IRQn` (19) | `CAN1_RX0_IRQn` (20) | `CAN1_RX1_IRQn` (21) | `CAN1_SCE_IRQn` (22) |
| STM32F107xC (CAN2) | `CAN2_TX_IRQn` (63) | `CAN2_RX0_IRQn` (64) | `CAN2_RX1_IRQn` (65) | `CAN2_SCE_IRQn` (66) |

- **Stop before the clock.** Call `Stop()` before the controller's clock is switched off. With the clock off, `IrqHandler()` cannot clear a flag.

## Shared SRAM With USB (STM32F103xB and xE)

On the low, medium, high and XL density parts the USB device and the bxCAN share one 512-byte packet memory. RM0008 section 24.2 says it is accessed through CAN and USB exclusively, so the two cannot use it concurrently (the memory is in section 23.2). RM0008 says the shared SRAM is fully accessible only on those densities, not on the connectivity line, so this limit is stated for the F103 parts.

`Initialization()` (and so `SetParameters()`) returns `busy` while the USB clock (`RCC_APB1ENR_USBEN`) is on, before it writes any register. The USB device adapter refuses the opposite way, while `CAN1EN` is on. Both checks read the clock bits through `SharedSramF1.h`, which compiles only where the `USB` and `CAN1` peripherals exist. With both clocks on, both sides refuse, so the BSP keeps one of the two clocks off.

## Filter Banks

| Part | Banks | Owner |
|------|-------|-------|
| STM32F103 (CAN1 only) | 0 to 13 | CAN1 |
| STM32F107xC | 0 to 27 | CAN1 owns 0 to 13, CAN2 owns 14 to 27 (`CAN2SB` in `CAN_FMR`, RM0008 section 24.9.4) |

`GetFilterCount()` returns the count of the controller, and `SetFilter()` returns `outOfRange` above it. A filter is refused with `busy` while the controller is started.

## Timing

The bit timing is searched from 8 to 25 quanta per bit. The bit rate error is at most 0.5 %, and the sample point is within 20 permille (2 %) of the request after the register limits. A request that cannot meet both is refused with `invalidParameter`.

Example: 500 kbit/s on the 36 MHz APB1 clock is prescaler 9 and 8 quanta, with TS1 of 6 quanta. The sample point is 7/8, which is 87.5 %.

## What Works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Stops the controller, writes MCR and BTR, and leaves it stopped. Modes `Normal`, `ListenOnly`, `InternalLoopback` and `ExternalLoopback`. `automaticRetransmission` and `automaticBusOffRecovery` set NART and ABOM. |
| `Start()`, `Stop()` | `Stop()` aborts the frames waiting in the mailboxes before it leaves the bus. |
| `SetFilter()`, `ClearFilter()` | 32-bit mask mode, filters to FIFO 0. Standard and extended identifiers. |
| `Send()` | Places a frame in a free mailbox and returns. `busy` when all three are taken. Callable from an interrupt. |
| `CanSend()` | `true` when a mailbox is empty. |
| `Receive()` | Takes the oldest frame of FIFO 0. `notAvailable` while `onReceive` is set. |
| `SetOnReceive()` | Interrupt-driven reception, see below. |
| `GetBusState()`, `GetErrorCounters()`, `RecoverFromBusOff()` | As the contract. |
| `IrqHandler()` | Transmit complete and error, FIFO 0 frames, FIFO 0 and FIFO 1 overrun, and the status error interrupt. |

### Reception

Frames pass a filter into FIFO 0. With `onReceive` set, the FIFO 0 interrupt reads them. `SetOnReceive()` is the only correct way to change the handler: it enables FMPIE0 when a handler is set while a frame is waiting in FIFO 0, and clears it when the handler is cleared. The FIFO 0 pending interrupt is level-triggered (RM0008 section 24.8): it is raised while FMP0 is not zero and FMPIE0 is set. A frame that waits from before the handler is therefore served at once.

A plain assignment to the field does neither, so use `SetOnReceive()`.

## Deinitialization

`Deinitialization()` takes the controller off the bus. It aborts the pending transmit requests (TSR ABRQ), requests initialization mode, then requests sleep mode (SLEEP) and waits for SLAK in MSR. It clears IER, so none of the controller's interrupts stays enabled, and resets the cached bus state to stopped. The filter banks (FMR, FM1R, FS1R, FFA1R, FA1R and the filter registers), the bit timing (BTR) and the APB1 clock are not written. The F1 LL sources have no bxCAN functions (`stm32f1xx_hal_can.c` is the only CAN source), so the registers are written directly, in the order `Stop()` uses.

On an APB1 clock that is off the call returns `notReady`, with nothing changed. A sleep request that is not acknowledged within the adapter's timeout returns `timeout`; the interrupts are then still on, and the call can be repeated. The after-hook runs only on success.

`Start()`, `Stop()`, `SetFilter()`, `ClearFilter()`, `Send()`, `Receive()` and `RecoverFromBusOff()` return `noInit` until `SetParameters()` brings the controller back. `SetParameters()` itself works after the call. The destructor calls `Deinitialization()` only for an initialized adapter. The clock, the pins and the NVIC vectors stay with the BSP, in `afterPeripheryDeinitialization`.

## Errata

The numbers are those of the summary table and the contents of ES096 Rev 15 (STM32F101x8/B, F102x8/B and F103x8/B, "Errata sheet"). The body text of the sheet repeats the headings one number off in places, so the contents numbers are used here.

- ES096 2.11.1 (bxCAN time-triggered communication mode not supported; ES0340 2.14.1 and ES022 2.12.1 say the same, and TTCM must stay clear): the adapter has no time-triggered parameter, and it never writes TTCM in CAN_MCR, so the mode is off. Frame timestamps are the RDTR.TIME value, with no TTCM timestamping. There is no workaround, and the erratum is not reachable through the adapter.
- ES096 2.3.1 (USART1_RTS and CAN_TX; ES0340 2.3.1 is the same item): with USART1 clocked, CAN not clocked and PA12 an alternate function output, PA12 is held at 1, so USART1_RTS cannot be used. The adapter cannot see USART1. The BSP workaround: when USART1_RTS is used, remap CAN with CAN_REMAP to 10 or 11 when CAN is used, or to the unused setting 01 when CAN is not used (see the pins above). The adapter does not write AFIO, so the BSP must do this.

## Not Supported

- CAN FD. `SetParameters()` with a data bitrate returns `notSupported`, and `Send()` with an fd frame returns `invalidParameter`.
- Time-triggered communication (TTCM is off, ES096 2.11.1). The timestamp is the 16-bit RDTR.TIME value in bit times, and it wraps every 65536 bit times.
- FIFO 1 reception. Nothing is routed to FIFO 1; its overrun flags are served by the RX1 vector.
- CAN2 on the connectivity line is compiled, but it has no host test in this worktree. Check it on the F107 before you rely on it.
