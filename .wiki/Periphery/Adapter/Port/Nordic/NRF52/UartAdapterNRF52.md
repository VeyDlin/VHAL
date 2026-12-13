# UartAdapterNRF52

The [UART adapter](../../../UartAdapter.md) on the nRF52840 UARTE peripheral: EasyDMA, blocking transfers, and interrupt-driven asynchronous transfers.

Header: `#include <Adapter/Port/Nordic/NRF52/UartAdapterNRF52.h>`

Class: `UartAdapterNRF52`. Alias: `AUart`. The constructor takes the peripheral (`NRF_UARTE0` or `NRF_UARTE1`) and the pins, as pin numbers (port * 32 + pin):

```cpp
UartAdapterNRF52 uart(NRF_UARTE0, UartAdapterNRF52::Pins{ .txd = 6, .rxd = 8 });
```

`Pins::rts` and `Pins::cts` are used only with `FlowControl::RtsCts`. A pin left at `UartAdapterNRF52::noPin` is refused when the mode or the flow control needs it.

## Instances

| Instance | Base address | Shares its register block with |
|----------|--------------|--------------------------------|
| `NRF_UARTE0` | 0x40002000 | `NRF_UART0`, the legacy UART. Use one of the two. |
| `NRF_UARTE1` | 0x40028000 | nothing |

The MDK base addresses are `nrf52840.h` lines 2996 and 2997 (UART0 and UARTE0) and line 3056 (UARTE1). The interrupt line of UARTE0 is `UART0_UARTE0_IRQn` (`nrf52840.h` line 87). The board's vector is `UARTE0_UART0_IRQHandler` (`gcc_startup_nrf52.S` line 95). The board calls `IrqHandler()` from that vector for the asynchronous transfers. `NRF_UARTE1` has its own line, `UARTE1_IRQn` (`nrf52840.h` line 123). The adapter never sets the NVIC: the line belongs to the board, and it is shared with the other peripherals of an instance.

## Pins

`SetParameters()` configures the transmit pin as an output and the receive pin as an input. When both are the same pin, the pin is an output with its input buffer connected: the transmitter drives it and the receiver reads it. This is the single-wire loopback of the self-test. The MDK gives each PSEL register its own pin (`UARTE_PSEL_TXD` and `UARTE_PSEL_RXD`, `nrf52840_bitfields.h` line 17307), and both belong to the one peripheral, so the pin has one driver.

The flow-control pins are configured only with `FlowControl::RtsCts`. The pins a mode does not use keep the configuration they had.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()` | Checks the options, then disables the peripheral, sets the pins, the baud rate and the frame, and enables it. A refused call keeps the previous parameters. |
| `Write`, `WriteArray`, `WriteString` | Blocking. A piece is at most 0xFFFF bytes. A buffer outside RAM goes through a 256-byte bounce buffer, in pieces of that size. Returns `notSupported` in `Mode::Rx`. |
| `Read`, `ReadArray` | Blocking, up to the timeout of `SetTimeout()` for each piece. On a timeout the receiver is stopped and `timeout` is returned. Returns `notSupported` in `Mode::Tx`. |
| `WriteArrayAsync`, `WriteAsync`, `WriteStringAsync` | The transmit runs in the interrupt. `GetTxState()` is `busy` until the end, then `ready`. The buffer must be in RAM and at most 0xFFFF bytes; otherwise `invalidParameter`. |
| `ReadArrayAsync`, `ReadAsync` | The receive runs in the interrupt. `GetRxState()` is `busy` until the end, then `ready`. The buffer must be in RAM and at most 0xFFFF bytes; otherwise `invalidParameter`. |
| `AbortTransmit()`, `AbortReceive()` | `TASKS_STOPTX` or `TASKS_STOPRX`. An asynchronous transfer that is stopped completes with the amount it moved. |
| `IrqHandler()` | Completes the asynchronous transfers, calls `onInterrupt` with `Irq::Tx` or `Irq::Rx`, and reports the error bits through `onError`. |
| `Deinitialization()` | Stops and disables the peripheral and clears its interrupt bits. The pins are left as they are. |

### Frame and baud rate

| Option | Result |
|--------|--------|
| `baudRate` | One of the BAUDRATE values: 1200, 2400, 4800, 9600, 14400, 19200, 28800, 31250, 38400, 56000, 57600, 76800, 115200, 230400, 250000, 460800, 921600, 1000000. Any other rate is `invalidParameter`. The accuracy depends on the HFCLK source (`nrf52840_bitfields.h` line 17359). |
| `parity` `None`, `Even` | Supported. `Even` sets the PARITY field to Included (`nrf52840_bitfields.h` line 17438). |
| `parity` `Odd` | `notSupported`. The PARITY field has only Excluded and Included, and Included is the even bit. |
| `stopBits` `B1`, `B2` | Supported. `CONFIG.STOP` (bit 4) selects one or two stop bits (`nrf52840_bitfields.h` lines 17428 to 17432). |
| `dataBits` `B8` | Supported. The data is eight bits, and the parity bit is added to it. |
| `dataBits` `B7` | `notSupported`. The register has no data-length field. |
| `overSampling` `B16` | Accepted. The register has no oversampling field, so nothing is written. |
| `overSampling` `B8` | `notSupported`. |
| `mode` `Tx`, `Rx`, `TxRx` | `Tx` leaves the receive pin disconnected, and `Rx` leaves the transmit pin disconnected. |
| `flowControl` `None`, `RtsCts` | Supported. `CONFIG.HWFC` (bit 0) is set for `RtsCts`, and both `Pins::rts` and `Pins::cts` must be pins. |
| `flowControl` `Rts`, `Cts` | `notSupported`. The hardware has one flow-control switch for both lines. |

## Errors

The ERRORSRC bits are read after each piece and cleared by writing them back (`nrf52840_bitfields.h` lines 17254 to 17281). Each bit is reported through `onError`:

| ERRORSRC bit | `Error` |
|--------------|---------|
| OVERRUN (bit 0) | `Overrun` |
| PARITY (bit 1) | `Parity` |
| FRAMING (bit 2) | `Frame` |
| BREAK (bit 3) | `Frame` (the contract has no break error) |

The noise error is not reported by the hardware, so `Error::Noise` never occurs. A blocking `Read` that sees an error bit returns `error` after the piece. An asynchronous receive completes with `ready`, and its errors go to `onError`.

An error does not stop the receive. A byte with a parity error is stored and counts toward the length. A byte with a framing error is not stored, so a receive of n bytes completes only after n good or parity-error bytes. Nordic documents this for the nRF52832 UARTE ("Error conditions", https://docs.nordicsemi.com/r/bundle/ps_nrf52832/page/uarte.html), and the self-test shows the same on the nRF52840.

New parameters stop a transfer in progress and set its state back to `ready`, as `Deinitialization()` does.

## Not supported

- Continuous asynchronous modes: `SetContinuousAsyncRxMode()` and `SetContinuousAsyncTxMode()` return `notSupported`, as the base does.
- Data lengths other than eight bits, odd parity, two-bit oversampling, and flow control with only one of RTS and CTS.

## Errata and sequences

The adapter codes no UARTE errata workaround. The two workarounds in nrfx's `nrfx_uarte.c` do not apply to this chip or to this adapter: the enable anomaly (`apply_workaround_for_enable_anomaly`, called at lines 215 to 217) is keyed to nRF53 erratum 44 and nRF91 erratum 23, whose enable macros are defined only in the nRF53 and nRF91 MDK headers (`nrf53_erratas.h` line 2052, `nrf91_erratas.h` line 1024), so the nRF52840 build compiles the check to false (`nrf_common.h` lines 242 to 245). The FLUSHRX workaround (`nrfx_uarte.c` line 55) is used only by the keep-FIFO flag, which the adapter does not use.

The sequences follow nrfx: a receive is stopped with `TASKS_STOPRX` and the adapter waits for `EVENTS_RXTO` (`nrfx_uarte.c` lines 1508 to 1522 and 1573 to 1575). A transmit is stopped with `TASKS_STOPTX` and the adapter waits for `EVENTS_TXSTOPPED`.

## Self-test

`NRF52840UartI2cTest` (`.demo/NRF52840`, `Application/DemoUartI2cTest`) runs the UART tests over RTT. The pin is P0.06 for both directions, so no wiring is needed. The tests are:

- the refusals: odd parity, seven data bits, and a baud rate outside the register;
- 9600, 115200 and 1 Mbaud: a blocking read that times out with nothing received; a blocking write from flash into an armed asynchronous read, which loops back; an asynchronous write and read of 32 bytes;
- a parity error and a framing error, each sent as a frame bit-banged on the same pin, read by an armed asynchronous receive. The parity-error byte completes the receive; the framing-error byte is skipped, and the good frame sent after it completes the receive.

The bit-banged frames use the DWT cycle counter, so the frame timing depends on `SystemCoreClock`. They switch the pin's pull resistor between up and down, not its output driver: while PSEL.RXD selects the pin, a GPIO output on it did not reach the receiver on the board. The self-test enables the UARTE0 interrupt line itself (`UART0_UARTE0_IRQn`), as a board does. A blocking read that receives data is not in the self-test: with one peripheral on one pin, a blocking receive can run only while something else sends, and the self-test has no second sender.
