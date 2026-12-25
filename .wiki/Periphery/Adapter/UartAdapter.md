# UartAdapter

Abstract adapter for UART/USART peripherals. Provides synchronous and asynchronous byte-oriented communication with configurable baud rate, parity, stop bits, and flow control.

Header: `#include <Adapter/UartAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class UartAdapter : public IAdapter;
```

`HandleType` — platform-specific UART register structure (e.g., `USART_TypeDef` on STM32, `CMSDK_UART_TypeDef` on ENS).

## Parameters

```cpp
struct Parameters {
    uint32 baudRate = 115200;
    StopBits stopBits = StopBits::B1;
    Parity parity = Parity::None;
    Mode mode = Mode::TxRx;
    FlowControl flowControl = FlowControl::None;
    OverSampling overSampling = OverSampling::B16;
    DataBits dataBits = DataBits::B8;
};
```

| Field | Options | Default | Description |
|-------|---------|---------|-------------|
| `baudRate` | any `uint32` | `115200` | Communication speed in bits/second |
| `stopBits` | `B1`, `B2` | `B1` | Number of stop bits |
| `parity` | `None`, `Even`, `Odd` | `None` | Parity check mode |
| `mode` | `Tx`, `Rx`, `TxRx` | `TxRx` | Direction of communication |
| `flowControl` | `None`, `Rts`, `Cts`, `RtsCts` | `None` | Hardware flow control |
| `overSampling` | `B8`, `B16` | `B16` | Oversampling ratio |
| `dataBits` | `B7`, `B8` | `B8` | Data bits in each frame. The parity bit, when parity is on, is added on top of them |

## Frame

A frame is `dataBits` data bits, then the parity bit when `parity` is `Even` or `Odd`, then `stopBits` stop bits. The default is 8 data bits, so `{ .parity = Parity::Even }` is 8E1, the Modbus RTU frame. Every port that accepts the `Parameters` sends the same frame for them.

On the STM32 ports the parity bit takes the top bit of the USART word, so the word is one bit longer than the data when parity is on:

| `dataBits` | `parity` | Word length | Receive mask |
|------------|----------|-------------|--------------|
| `B7` | `None` | 7 bits | `0x7F` |
| `B7` | `Even`, `Odd` | 8 bits | `0x7F` |
| `B8` | `None` | 8 bits | `0xFF` |
| `B8` | `Even`, `Odd` | 9 bits | `0xFF` |

The receive mask follows `dataBits` only. The parity bit is never returned in a byte. The F4 USART has no 7-bit word, so `dataBits = B7` with `parity = None` returns `notSupported` from `SetParameters()` on F4, and the port is left unchanged. The other STM32 families support every combination.

`SetParameters()` on a running STM32 port disables the USART, configures it and enables it again, so a byte that is being sent or received at that moment is lost.


## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `DataBits` | `B7`, `B8` | Data bits per frame, without the parity bit |
| `Irq` | `Tx`, `Rx` | Interrupt source type |
| `Error` | `None`, `Parity`, `Noise`, `Frame`, `Overrun` | Error types |

## Synchronous API

| Method | Return | Description |
|--------|--------|-------------|
| `Write(DataType data)` | `ResultStatus` | Send a single value. The width is the type: a bare `int` is refused at compile time, so write `uint8{0x41}`, a variable of the type, `'A'`, or `Write<int32>(value)` |
| `WriteArray(std::span<const uint8> bytes)` | `ResultStatus` | Send the bytes of a `std::array<uint8, N>`, a C array or a span. A span longer than 32 bits returns `outOfRange` and nothing is sent |
| `WriteArray(DataType* buffer, uint32 size)` | `ResultStatus` | Send `size` values of `DataType` |
| `WriteString(std::string_view text)` | `ResultStatus` | Send the characters of `text`, without a terminating zero. A text longer than 32 bits returns `outOfRange` |
| `Read<DataType>()` | `Result<DataType>` | Read one value of `DataType` (`sizeof(DataType)` bytes). For several values use `ReadArray()` |
| `ReadArray(std::span<uint8> bytes)` | `ResultStatus` | Receive `bytes.size()` bytes. A span longer than 32 bits returns `outOfRange` |
| `ReadArray(DataType* buffer)` | `ResultStatus` | Receive one value of `DataType` through a pointer, as `ReadArray(buffer, 1)` does |
| `ReadArray(DataType* buffer, uint32 size)` | `ResultStatus` | Receive `size` values of `DataType` |

A C array needs its count, because the count decides the number of bytes: `ReadArray(std::span(buffer))` reads the whole array, and `ReadArray(buffer, 1)` reads one element. `ReadArray(buffer)` with a C array does not compile.


## Asynchronous API

| Method | Return | Description |
|--------|--------|-------------|
| `WriteAsync(DataType& data)` | `ResultStatus` | Non-blocking send of one value. `data` is a non-const lvalue: a temporary does not compile |
| `WriteArrayAsync(std::span<const uint8> bytes)` | `ResultStatus` | Non-blocking send of the bytes. A span longer than 32 bits returns `outOfRange` |
| `WriteArrayAsync(DataType* buffer, uint32 size)` | `ResultStatus` | Non-blocking send of `size` values |
| `WriteStringAsync(std::string_view text)` | `ResultStatus` | Non-blocking send of the characters of `text` |
| `ReadAsync(DataType& data)` | `ResultStatus` | Non-blocking read of one value into `data` (`sizeof(DataType)` bytes) |
| `ReadArrayAsync(std::span<uint8> bytes)` | `ResultStatus` | Non-blocking receive into the bytes |
| `ReadArrayAsync(DataType* buffer)` | `ResultStatus` | Non-blocking receive of one value through a pointer, as `ReadArrayAsync(buffer, 1)` does |
| `ReadArrayAsync(DataType* buffer, uint32 size)` | `ResultStatus` | Non-blocking receive of `size` values |

As for `ReadArray`, a C array needs its count: `ReadArrayAsync(std::span(buffer))` or `ReadArrayAsync(buffer, n)`. Without a count the call does not compile.

Every asynchronous call returns `invalidParameter` for a size of 0 (a `WriteStringAsync("")` included), and sends or receives nothing. The synchronous calls keep their behaviour.

**The buffer must live until the transfer ends.** The port keeps the address of the buffer and moves the bytes after the call has returned, in the interrupt. The caller keeps the buffer (for `WriteAsync` and `ReadAsync`, the variable `data`) unchanged and alive until the transfer has ended: the complete or error callback. A variable that is local to a function that returns before the transfer ends is a fault.

## Configuration & Control

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply configuration and reinitialize |
| `SetTimeout(uint32 val)` | `void` | Set timeout for synchronous operations (ms) |
| `SetTimeout(std::chrono::milliseconds)` | `ResultStatus` | The same in a duration, for example `SetTimeout(200ms)`. A negative duration, or one above 2^32 - 1 ms, returns `invalidParameter` and the timeout stays as it was |
| `SetContinuousAsyncTxMode(bool)` | `ResultStatus` | Continuous TX. Returns `notSupported` on every STM32 port and on the base class |
| `SetContinuousAsyncRxMode(bool)` | `ResultStatus` | Enable/disable continuous RX interrupt mode |
| `GetLastRxData()` | `uint16` | Get last received byte |
| `GetRxState()` | `ResultStatus` | Get RX state (`ready`, `busy`, `error`) |
| `GetTxState()` | `ResultStatus` | Get TX state |
| `GetRxDataCounter()` | `uint32` | Bytes received by the current asynchronous read. Counts past 64 KB |
| `GetTxDataCounter()` | `uint32` | Bytes sent by the current asynchronous write. Counts past 64 KB |
| `AbortReceive()` | `void` | Abort active receive operation |
| `AbortTransmit()` | `void` | Abort active transmit operation |
| `AbortAll()` | `void` | Abort all operations |
| `IrqHandler()` | `void` | Must be called from the UART IRQ handler |

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onInterrupt` | `Callback::Function<void(Irq irqType)>` | Called when TX/RX completes asynchronously |
| `onError` | `Callback::Function<void(Error errorType)>` | Called on communication error |

Replace a callback while its interrupt may run with its setter: `SetOnInterrupt(handler)` and `SetOnError(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

## ESP32 Port

`AUart` is `UartAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/UartAdapterESP.h`), built on the ESP-IDF UART driver. `HandleType` is `void`.

```cpp
AUart(uart_port_t uartPort, int tx, int rx, int rts = UART_PIN_NO_CHANGE, int cts = UART_PIN_NO_CHANGE, uint32 bufSize = 1024);
```

- `bufSize` is the driver RX and TX ring buffer size in bytes.
- `Parameters::mode` and `Parameters::overSampling` are not applied on ESP32. `baudRate`, `dataBits`, `stopBits`, `parity` and `flowControl` are applied. `dataBits` maps to `UART_DATA_7_BITS` or `UART_DATA_8_BITS`.
- `IrqHandler()` does nothing on ESP32. The driver handles its own interrupts.
- `SetContinuousAsyncTxMode()` returns `notSupported`.
- `ReadArrayAsync` (`ReadAsync`, `ReadArrayAsync`):
  - Returns `notAvailable` while continuous RX mode is on.
  - Returns `busy` while a read is in progress.
  - Returns `noInit` before `SetParameters()` has installed the driver.
  - Fills the buffer in the background. `onInterrupt(Irq::Rx)` is called once, when the buffer is full.
- Continuous RX mode (`SetContinuousAsyncRxMode(true)`): `onInterrupt(Irq::Rx)` is called for every received byte. Read the byte with `GetLastRxData()` in the callback. `SetContinuousAsyncRxMode(true)` returns `busy` while an asynchronous read is in progress.
- RX callbacks and `onError` run in a background FreeRTOS task (`uart_rx`), not in an interrupt context. The task is created on first use and stopped when `SetParameters()` reinitializes the port.
- `WriteArrayAsync` and the other asynchronous writes copy the data into the driver TX buffer and call `onInterrupt(Irq::Tx)` from the calling context before returning.
- `onError` reports `Error::Overrun` (FIFO overflow or buffer full), `Error::Frame` and `Error::Parity`. `Error::Noise` is not reported.
- Synchronous `Read` returns `timeout` when fewer bytes than requested arrive within the timeout. Synchronous `Write` returns `timeout` when the TX buffer does not drain within the timeout.
- `Deinitialization()` stops the `uart_rx` task and then calls `uart_driver_delete()` for the port the adapter installed (`esp_driver_uart/src/uart.c`). That call releases the pins the driver routed: it disables the TX output and disconnects the RX signal. The BSP's `afterPeripheryDeinitialization` clears the clock and the pin configuration it set. A failed delete returns `error` and keeps the driver; the receive task has already stopped, and a second call deletes the driver. Until the next successful `SetParameters()`, every transfer returns `noInit`. On `UART_NUM_0`, the console port, the release removes the driver this adapter installed, so the console loses the driver while the adapter is deinitialized.
- The destructor calls `Deinitialization()` only for an initialized adapter.

## STM32 Ports

`AUart` is `UartAdapterF4`, `UartAdapterG0` or `UartAdapterG4`, with `HandleType` = `USART_TypeDef`.

- `SetParameters()` waits for the transmitter (TEACK) and the receiver (REACK) that the `mode` enables, up to `SetTimeout()`, and returns `timeout` when one does not come. A receive-only port waits for REACK alone.
- Continuous TX (`SetContinuousAsyncTxMode(true)`) returns `notSupported`. Continuous RX is supported.
- Transfers above 64 KB are counted in full: the counters are `uint32`.

### Deinitialization on F4

`Deinitialization()` ends the transfers and the interrupts of the USART, then resets its own instance through `LL_USART_DeInit()`, which pulses only this USART's RCC reset bit. The clock, the pins and the NVIC line stay with the BSP's `afterPeripheryDeinitialization`. A failed reset returns `error`, and the port stays initialized. The destructor turns an initialized port off.

### Deinitialization on G0

`Deinitialization()` aborts both transfers with their interrupts disabled, then resets this USART or LPUART alone through its own RCC reset bit: `LL_LPUART_DeInit` for LPUART1, `LL_USART_DeInit` for a USART. The other instances and the clock, pins and NVIC line are left to the BSP's `afterPeripheryDeinitialization`. The public transfer and receive operations return `noInit` until the next successful `SetParameters()`. The destructor calls `Deinitialization()` only for an initialized instance.

### Shared vector on G0

USART3, USART4 and LPUART1 share `USART3_4_LPUART1_IRQn`. The application's handler for that vector calls `IrqHandler()` of every UART adapter on it. Each adapter reads the flags and the interrupt enables of its own USART only, so the call that belongs to another USART does nothing. No adapter needs to know which USART fired.

## BSP Configuration Example (STM32)

```cpp
// Bsp.h
class Bsp {
public:
    static AUart consoleSerial;
};

// Bsp.cpp
AUart Bsp::consoleSerial = { USART1 };

void Bsp::InitAdapterPeripheryEvents() {
    consoleSerial.beforePeripheryInitialization = []() {
        LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_USART1);

        AGpio::AlternateInit({ GPIOA, 9,  1, AGpio::Pull::Up, AGpio::Speed::VeryHigh }); // TX
        AGpio::AlternateInit({ GPIOA, 10, 1, AGpio::Pull::Up, AGpio::Speed::VeryHigh }); // RX

        NVIC_SetPriority(USART1_IRQn, 0);
        NVIC_EnableIRQ(USART1_IRQn);

        return ResultStatus::ok;
    };
}

// DeviceIrq.cpp
void USART1_IRQHandler() {
    Bsp::consoleSerial.IrqHandler();
}
```

## Deinitialization on ENS 001

`Deinitialization()` ends a running receive and a running transmit through `AbortReceive()` and `AbortTransmit()`, which clear the three interrupt enables in `IER` (RDAI_EN, THRE_EN and RLSI_EN). A continuous receive mode is cleared with them. The device header names no reset bit for the block, so the divisor, the line control and the FIFO setting keep the values `Initialization()` wrote. The clock gate (`APB_CLKEN` bits 0 and 1) stays on, because the BSP owns the clock. A failing before-hook changes nothing. After a successful call, the operations that return a status return `noInit` until the next `SetParameters()`. The destructor turns an initialized port off.

## Usage Example

```cpp
// Configure
Bsp::consoleSerial.SetParameters({
    .baudRate = 9600,
    .stopBits = AUart::StopBits::B1,
    .parity = AUart::Parity::None,
    .mode = AUart::Mode::TxRx
});

// Synchronous write
Bsp::consoleSerial.WriteString("Hello VHAL\r\n");

// Asynchronous read with callback
Bsp::consoleSerial.onInterrupt = [](AUart::Irq irq) {
    if (irq == AUart::Irq::Rx) {
        auto data = Bsp::consoleSerial.GetLastRxData();
        // process received byte
    }
};
Bsp::consoleSerial.SetContinuousAsyncRxMode(true);
```
