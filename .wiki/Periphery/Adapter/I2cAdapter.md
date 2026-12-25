# I2cAdapter

Abstract adapter for I2C (Inter-Integrated Circuit) peripherals. Supports master/slave modes, 7/10-bit addressing, configurable speed up to Fast Mode Plus, and both synchronous and asynchronous register-addressed communication.

Header: `#include <Adapter/I2cAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class I2cAdapter : public IAdapter;
```

`HandleType` — platform-specific I2C register structure.

## Parameters

```cpp
struct Parameters {
    Speed speed = Speed::Standard;
    Mode mode = Mode::Master;
    AddressingMode addressingMode = AddressingMode::B7;
    uint8 slaveAddress = 0;
    DutyCycle dutyCycle = DutyCycle::D2;
    bool analogFilter = false;
    uint8 digitalFilter = 0;
    bool clockStretching = true;
    uint8 riseTimeNs = 100;
    uint8 fallTimeNs = 10;
};
```

| Field | Options | Default | Description |
|-------|---------|---------|-------------|
| `speed` | `Low(10kHz)`, `Standard(100kHz)`, `Fast(400kHz)`, `FastPlus(1MHz)` | `Standard` | Bus clock speed |
| `mode` | `Master`, `Slave` | `Master` | I2C role |
| `addressingMode` | `B7`, `B10` | `B7` | Address bit width |
| `slaveAddress` | `uint8` | `0` | Own address in slave mode |
| `dutyCycle` | `D2`, `D16_9` | `D2` | Clock duty cycle (Fast mode) |
| `analogFilter` | `bool` | `false` | Enable analog noise filter |
| `digitalFilter` | `0..15` | `0` | Digital filter width |
| `clockStretching` | `bool` | `true` | Allow slave clock stretching |
| `riseTimeNs` | `uint8` | `100` | SDA/SCL rise time (ns) |
| `fallTimeNs` | `uint8` | `10` | SDA/SCL fall time (ns) |

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Error` | `None`, `SlaveAddressMatch`, `Busy`, `ArbitrationLost`, `OverUnderRun`, `AcknowledgeFailure`, `MisplacedStartStop` | Error types |

## API

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `ResultStatus` | Apply configuration |
| `SetTimeout(uint32 time)` | `void` | Set timeout for sync operations (ms) |
| `SetTimeout(std::chrono::milliseconds)` | `ResultStatus` | The same in a duration, for example `SetTimeout(200ms)`. A negative duration, or one above 2^32 - 1 ms, returns `invalidParameter` and the timeout stays as it was |
| `Await()` | `ResultStatus` | Block until the async operation completes, or until the timeout from `SetTimeout` expires (returns `timeout`). The default timeout is 1000 ms. A timeout does not stop the transfer: the bus stays busy until the interrupt completes it |
| `SetSlaveListen(bool mode)` | `ResultStatus` | Enable/disable slave listen mode. `SetSlaveLiisten` is deprecated and forwards to it |
| `SupportsSlaveHold()` | `bool` | `true` when the port can hold the bus after an address match (see [Slave Hold](#slave-hold)) |
| `HoldSlave()` | `ResultStatus` | Holds the bus after an address match. Valid only inside `onSlaveAddressMatch`; `busy` elsewhere on a port that can hold, and `notSupported` on a port with no hold, inside the callback and outside it |
| `ReleaseSlave()` | `ResultStatus` | Lets a held transfer go on, from a thread. `ok` and no effect when nothing is held, on an adapter that implements slave mode; `notSupported` on an adapter with no slave mode at all |
| `CheckDevice(uint8 addr, uint16 repeat = 1)` | `ResultStatus` | Ping a device address |
| `CheckDeviceAsync(uint8 addr, uint16 repeat = 1)` | `ResultStatus` | Async device check |
| `Scan(uint8* list, uint8 size)` | `Result<uint8>` | Scan bus, returns number of found devices |
| `ScanAsync(uint8* list, uint8 size)` | `Result<uint8>` | Async bus scan |
| `Write<DataType, AddressType>(uint8 device, AddressType address, DataType data)` | `ResultStatus` | Write one typed value to a register. The width of `data` is its type: a bare `int` is refused at compile time (`Write<int32>(...)` names it). The address is `uint8` or `uint16`: a bare literal is refused, so write `uint8{0x10}` |
| `WriteArray<DataType, AddressType>(uint8 device, AddressType address, DataType* buffer, uint32 size)` | `ResultStatus` | Write a typed array to a register |
| `WriteArray<AddressType>(uint8 device, AddressType address, std::span<const uint8> bytes)` | `ResultStatus` | Write the bytes of a `std::array`, a C array or a span to a register. A span longer than 32 bits returns `outOfRange` |
| `Read<DataType, AddressType>(uint8 device, AddressType address)` | `Result<DataType>` | Read one typed value from a register. Use `ReadArray` for more than one. The address is `uint8` or `uint16` |
| `ReadArray<AddressType>(uint8 device, AddressType address, DataType* buffer)` | `ResultStatus` | Read one value through a pointer, as `ReadArray(device, address, buffer, 1)` does |
| `ReadArray<DataType, AddressType>(uint8 device, AddressType address, DataType* buffer, uint32 size)` | `ResultStatus` | Read `size` values of `DataType` from a register |
| `ReadArray<AddressType>(uint8 device, AddressType address, std::span<uint8> bytes)` | `ResultStatus` | Read `bytes.size()` bytes from a register. A span longer than 32 bits returns `outOfRange` |
| `WriteAsync<DataType, AddressType>(uint8 device, AddressType address, DataType& data)` | `ResultStatus` | Start an async typed write of one value. `data` is a non-const lvalue: a temporary does not compile |
| `WriteArrayAsync<DataType, AddressType>(uint8 device, AddressType address, DataType* buffer, uint32 size)` | `ResultStatus` | Start an async typed array write |
| `WriteArrayAsync<AddressType>(uint8 device, AddressType address, std::span<const uint8> bytes)` | `ResultStatus` | Start an async write of the bytes. A span longer than 32 bits returns `outOfRange` |
| `ReadAsync<DataType, AddressType>(uint8 device, AddressType address, DataType& data)` | `ResultStatus` | Start an async read of one value into `data`. A temporary does not compile. Use `ReadArrayAsync` for more than one |
| `ReadArrayAsync<AddressType>(uint8 device, AddressType address, DataType* buffer)` | `ResultStatus` | Start an async read of one value through a pointer, as `ReadArrayAsync(device, address, buffer, 1)` does |
| `ReadArrayAsync<DataType, AddressType>(uint8 device, AddressType address, DataType* buffer, uint32 size)` | `ResultStatus` | Start an async read of `size` values |
| `ReadArrayAsync<AddressType>(uint8 device, AddressType address, std::span<uint8> bytes)` | `ResultStatus` | Start an async read into the bytes. A span longer than 32 bits returns `outOfRange` |

**The buffer must live until the transfer ends.** The port keeps the address of the buffer and moves the bytes after the call has returned, in the interrupt. The caller keeps every buffer of the call (for `WriteAsync` and `ReadAsync`, the variable `data`) unchanged and alive until the transfer has ended: the complete or error callback. A variable that is local to a function that returns before the transfer ends is a fault. The data of `WriteAsync` and `ReadAsync` is not copied.

A C array needs its count, because the count decides the number of bytes: `ReadArray(device, address, std::span(buffer))` reads the whole array, and `ReadArray(device, address, buffer, 1)` reads one element. `ReadArray(device, address, buffer)` with a C array does not compile. The asynchronous `ReadArrayAsync` follows the same rule.
| `WriteByteArray(uint8 device, uint16 addr, uint8 addrSize, uint8* data, uint32 size)` | `ResultStatus` | Write to device register |
| `ReadByteArray(uint8 device, uint16 addr, uint8 addrSize, uint8* data, uint32 size)` | `ResultStatus` | Read from device register |
| `WriteByteArrayAsync(...)` | `ResultStatus` | Async write |
| `ReadByteArrayAsync(...)` | `ResultStatus` | Async read |
| `IrqEventHandler()` | `void` | Call from I2C event IRQ |
| `IrqErrorHandler()` | `void` | Call from I2C error IRQ |

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onSlaveRead` | `Callback::Function<void(uint8 data)>` | Master wrote a byte (slave mode) |
| `onSlaveWrite` | `Callback::Function<uint8()>` | Master requests a byte (slave mode) |
| `onSlaveEndTransfer` | `Callback::Function<void()>` | Transfer ended (slave mode) |
| `onSlaveAddressMatch` | `Callback::Function<void(bool isRead)>` | Own address matched, before the first data byte (slave mode) |
| `onSlaveStop` | `Callback::Function<void(bool wasRead)>` | STOP condition received (slave mode) |
| `onError` | `Callback::Function<void(Error)>` | Communication error |
| `onComplete` | `Callback::Function<void()>` | Async operation completed |

Replace a callback while its interrupt may run with its setter: `SetOnSlaveRead(handler)`, `SetOnSlaveWrite(handler)`, `SetOnSlaveEndTransfer(handler)`, `SetOnSlaveAddressMatch(handler)`, `SetOnSlaveStop(handler)`, `SetOnError(handler)` and `SetOnComplete(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

## Contract

Every port must meet these rules. They cover the listen, the errors, the master calls and the hold.

- A port in slave mode returns `busy` from every master call: the blocking and asynchronous reads and writes, `CheckDevice`, `CheckDeviceAsync`, `Scan` and `ScanAsync`. The call touches no register.
- `SetParameters` returns `busy` while a slave listen is armed, or a hold or a replay is pending. Once `SetSlaveListen(false)` has returned, the parameters are accepted.
- `StopSlaveListen` (`SetSlaveListen(false)`): after it returns, no slave callback is called. A transfer it cuts (open, held or deferred) gets no `onSlaveStop` and no `onSlaveEndTransfer`. On a port that is not listening it touches nothing and returns `ok`. The one exception is a port with a late read end (the ESP32 port, see below): it reports a read end that is already pending inside `StopSlaveListen`, before the call returns.
- `onError` ends the current transfer, and no `onSlaveStop` or `onSlaveEndTransfer` follows for it.
- A port with no read-end event (the ESP32 port) reports a read's `onSlaveStop(true)` and `onSlaveEndTransfer()` at the next slave event, or inside `StopSlaveListen`.
- A port with no hold returns `notSupported` from `HoldSlave()`, inside the callback and outside it. `ReleaseSlave()` returns `ok` when nothing is held on an adapter that implements slave mode, whatever its current mode, and `notSupported` on an adapter with no slave mode at all.

## Slave Hold

A slave can keep the bus stretched after an address match, so the application can prepare the reply before the master clocks a byte. Ports with clock stretching (`SupportsSlaveHold()` is `true`) support it: the G0, G4, F1 and F4 ports, the ESP32 port for a read only (see below), and the nRF52 slave on TWIS, [I2cSlaveAdapterNRF52](Port/Nordic/NRF52/I2cSlaveAdapterNRF52.md).

- `HoldSlave()` is called inside `onSlaveAddressMatch`. The port acknowledges the address, keeps SCL low after the callback returns, and does not go on with the transfer. On the ESP32 port this holds only for a read: a held write is delivered at `ReleaseSlave()`, and the bus is not held. Outside that callback it returns `busy` on a port that can hold. A port with no hold returns `notSupported`, inside the callback and outside it.
- `ReleaseSlave()` is called from a thread. The port runs its address-match step again, so `onSlaveAddressMatch(isRead)` is called a second time for the same match. That call can serve it, or hold again: a second hold is replayed the same way, by the next `ReleaseSlave()`. Outside a held transfer it returns `ok` and does nothing.
- Stopping the listen (`SetSlaveListen(false)`) ends a hold, and on the G0 and G4 ports every stop in slave mode resets PE by the adapter's own sequence (clear, read back until 0, set). PE = 0 releases the bus, clears the pending STOPF and RXNE, and resets the status bits. The read-back is the adapter's, not ST's: STM32Cube's `LL_I2C_Init` has no read-back, it is a Disable, a set and an Enable. A read of 0 shows that the bit has cleared; the 3-cycle minimum the LL note asks for (`stm32g0xx_ll_i2c.h:438`, `stm32g4xx_ll_i2c.h:438`) is not measured. A later `ReleaseSlave()` returns `ok` and does nothing. A stop on a port that is not listening touches nothing.

```cpp
volatile bool replyIsReady = false; // Shared with the callback: set from a thread, read in the interrupt

Bsp::i2c1.onSlaveAddressMatch = [](bool isRead) {
    if (!replyIsReady) {
        Bsp::i2c1.HoldSlave();
        return;
    }
    // Serve the match: reset the TX index here
};

// From a thread, once the reply is ready:
replyIsReady = true;
Bsp::i2c1.ReleaseSlave();
```

## Callback Order

The same order on every port, for one transaction:

- Write: `onSlaveAddressMatch(false)`, `onSlaveRead(byte)` for each byte, then `onSlaveStop(false)` and `onSlaveEndTransfer()`.
- Read: `onSlaveAddressMatch(true)`, `onSlaveWrite()` for each byte the master clocks, then `onSlaveStop(true)` and `onSlaveEndTransfer()`.
- Repeated START: the next `onSlaveAddressMatch` comes with no `onSlaveStop` before it.

## Bus Recovery

A slave that is reset in the middle of a transfer can keep SDA low after the master has restarted, and every later transaction then times out. Ports should release a held bus at initialisation, before the peripheral takes over the pins: clock SCL with SDA released, then send a STOP. The ESP32 port does this in `SetParameters()` and returns `ResultStatus::error` when SDA stays low.

## ESP32 Port

`AI2c` is `I2cAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/I2cAdapterESP.h`), built on the ESP-IDF I2C master driver. `HandleType` is `void`.

```cpp
AI2c(i2c_port_num_t port, int sda, int scl);
```

- Slave mode needs the IDF slave driver v2 (`CONFIG_I2C_ENABLE_SLAVE_DRIVER_VERSION_2`) and a chip with `SOC_I2C_SLAVE_CAN_GET_STRETCH_CAUSE`. Otherwise `Mode::Slave` returns `ResultStatus::notSupported`. The slave mode is described on the [ESP32 I2C port page](Port/ESP32/Common/I2cAdapter.md).
- Operations return `noInit` until `SetParameters()` has created the bus.
- Read and write calls with a device address of 128 or more return `ResultStatus::badAddress`. The address is compared against 128 only in these calls; `CheckDevice` and `Scan` do not check it.
- `digitalFilter`: when non-zero it is used as the glitch filter width. When zero, the driver uses 7.
- Asynchronous methods: `WriteByteArrayAsync` and `ReadByteArrayAsync` run the transfer on a worker task (see [Asynchronous master](#asynchronous-master)). `CheckDeviceAsync` and `ScanAsync` return `ResultStatus::notSupported`.
- Internal pull-ups: the bus is created with the internal pull-ups enabled when `analogFilter` is `false`, and with them disabled when `analogFilter` is `true`.
- Bus recovery: `SetParameters()` releases a held bus before it creates the driver bus. It sends nine SCL pulses with SDA released, then a STOP, on the same pins (bit-banged through GPIO). The nine pulses are sent even when SDA is already high, because a slave reset in the middle of a byte can release SDA between two bits and still expect the clocks. If SDA or SCL is still low after the pulses, `SetParameters()` returns `ResultStatus::error` and no bus is created.
- Recovery runs only when `SetParameters()` is called, so a sensor that hangs later in the session is not released until the next `SetParameters()`.
- `Deinitialization()` removes the devices this adapter attached (`i2c_master_bus_rm_device()`), then deletes the bus with `i2c_del_master_bus()`. The bus is deleted only when this adapter created it. A bus that another owner created on the port makes `SetParameters()` fail, and the adapter leaves that bus alone. A failed call returns `error` and keeps the handles it has not released. Until the next successful `SetParameters()`, every operation returns `noInit`. The pins stay as the BSP left them, to the BSP's `afterPeripheryDeinitialization`.

### Asynchronous master

The asynchronous master runs each transfer on a worker task, which the adapter creates on the first asynchronous call. The task has a
stack of 4096 bytes and priority 10, as the UART port's receive task has. A program that never calls an asynchronous method gets no task
and no stack. The adapter object still holds the asynchronous state, 24 bytes (the request, its flags and the task handle; measured on the
host build with a 32-bit RISC-V compiler), in every build.

- A start checks what the blocking call checks, and returns `busy` in slave mode. It then stores the request, sets the state to busy,
  wakes the task and returns `ok`. The buffers stay the caller's until the end, as on every port.
- The task runs the same transfer as the blocking call, with the adapter's timeout. It then sets the state to ready or error, and calls
  `onComplete`, or `onError` with the error kind of the table below.
- The callbacks run in the worker task, not in an interrupt, as the UART port's callbacks do.
- The blocking calls return `busy` while an asynchronous transfer runs. `Await()` works as on the other ports.
- `Deinitialization()` may be called from a callback. Inside the worker, it only sets the stop and wakes the task, which leaves once the
  callback returns. From another task, it waits for a running transfer to end (within the adapter's timeout plus 100 ms), then stops the
  task and deletes it. A request still pending when the task stops ends with `onError(Error::Busy)`.
- The IDF bus stays synchronous, so the blocking calls and the worker share one bus, under the IDF's bus lock.

The error kind of a failed asynchronous transfer comes from the IDF result of the transfer:

| IDF result | Error | Why |
|---|---|---|
| `ESP_ERR_INVALID_STATE` | `AcknowledgeFailure` | IDF v5.5.2 returns this one code for a NACK, a hardware (clock-stretch) timeout and a lost arbitration (`components/esp_driver_i2c/i2c_master.c:709-710`, `:780-785`), so they cannot be told apart |
| `ESP_ERR_TIMEOUT` | `Busy` | the transfer did not get the bus lock, which another user of the bus held (`i2c_master.c:990-991`) |
| anything else | `MisplacedStartStop` | |

So `AcknowledgeFailure` is not exact for a timeout or a lost arbitration. The VUB I2C links treat every error as a failed transfer, so the
difference does not change their behaviour.

`CheckDeviceAsync` and `ScanAsync` stay `notSupported`. The IDF's asynchronous bus mode is not used: it never calls back on a NACK or a
timeout, so a transfer to an absent device would never end.

## STM32 G4 Port

`AI2c` is `I2cAdapterG4` (`Periphery/Adapter/Port/STM32/G4/I2cAdapterG4.h`), on the I2C v2 IP (the same IP as G0). `HandleType` is `I2C_TypeDef`. The G0 port has its own copy of the register code, in `Periphery/Adapter/Port/STM32/G0/I2cAdapterG0.h`, with the same behaviour.

The master, blocking and asynchronous, is the same on both ports:

- `ReadByteArray`, `WriteByteArray`, `CheckDevice` and `Scan` block and poll with the `SetTimeout` value. `WriteByteArrayAsync` and `ReadByteArrayAsync` run on the event and error interrupts and call `onComplete` when the STOP ends the transfer.
- A register address of 0, 1 or 2 bytes goes out high byte first. A read with a register is a write of the register, a repeated START, then the read. A read with a register size of 0 starts at once.
- A transfer over 255 bytes continues in chunks of at most 255 bytes (RELOAD). The 600-byte transfers are in the host tests.
- Invalid: a register size above 2, a device address above 0x7F, a transfer with neither register nor data, and a read of 0 bytes. They return `ResultStatus::invalidParameter`.
- A NACK of the address or of a data byte sends a STOP. The blocking calls return `ResultStatus::error`. The asynchronous call also calls `onError(AcknowledgeFailure)`.
- Arbitration loss ends the transfer without a STOP. A bus error or an overrun ends it with a STOP. The asynchronous call reports each through `onError`.
- `CheckDeviceAsync` and `ScanAsync` return `ResultStatus::notSupported`.
- Timing is computed from the kernel clock the adapter is constructed with, the speed and the input filters. The rule and the bus limits are in [I2cAdapterG4](Port/STM32/G4/I2cAdapterG4.md). `SetParameters()` returns `ResultStatus::notSupported` when no value meets the limits.
- The port has no 10-bit addressing. `FastPlus` (1 MHz) returns `ResultStatus::notSupported`.

## STM32 G0 Port

`AI2c` is `I2cAdapterG0` (`Periphery/Adapter/Port/STM32/G0/I2cAdapterG0.h`). The slave and the master are the same as the G4 port's, in its own copy of the code (`G0/I2cAdapterG0.h`). The slave listen, the callbacks, the error abort and the master above apply to it too.

- Slave listen: `SetSlaveListen(true)` enables the own address (`Parameters::slaveAddress`, 7-bit), the address, NACK, error and STOP interrupts. Clock stretching follows `clockStretching` and is enabled by default.
- Slave hold: `HoldSlave()` and `ReleaseSlave()` work as in [Slave Hold](#slave-hold). A held match leaves ADDR set and ADDRIE off, so the clock stays stretched until `ReleaseSlave()` turns ADDRIE back on.
- Callbacks run from the interrupt, in this order for one transaction:
  - `onSlaveAddressMatch(isRead)` on every address match, before the first data byte. The application resets its TX index here, because the first TXIS follows.
  - `onSlaveRead(data)` for every byte the master writes.
  - `onSlaveWrite()` for every byte the master reads, called once per byte.
  - `onSlaveStop(wasRead)` and `onSlaveEndTransfer()` on every STOP.
- A bus error, arbitration loss or overrun calls `onError` and aborts the current transfer. The listen state stays armed, so the next transaction is served normally. A STOP callback may not follow the aborted transfer.
- Timing is computed from the kernel clock, the speed and the input filters, as on the G4 port ([I2cAdapterG0](Port/STM32/G0/I2cAdapterG0.md)). `Standard` (100 kHz) and `Fast` (400 kHz) are accepted; `FastPlus` returns `ResultStatus::notSupported`.
- Interrupts: call `IrqHandler()` from one vector that serves both `I2C_EV` and `I2C_ER`. It dispatches to `IrqErrorHandler()` when BERR, ARLO or OVR is set, and to `IrqEventHandler()` otherwise.

```cpp
Bsp::i2c1.SetParameters({
    .speed = AI2c::Speed::Fast,
    .mode = AI2c::Mode::Slave,
    .slaveAddress = 0x2A
});
Bsp::i2c1.onSlaveAddressMatch = [](bool isRead) {
    // Start a new transfer: reset the register pointer or TX index here
};
Bsp::i2c1.SetSlaveListen(true);

void I2C1_IRQHandler() {
    Bsp::i2c1.IrqHandler();
}
```

## Deinitialization on ENS 001

`Deinitialization()` ends a running asynchronous transfer with a STOP, disables the event, error and buffer interrupts (`I2C_CR2` bits 6 to 8), and clears the peripheral enable (`I2C_CR1` bit 0). The device header names no reset bit for the block, so no reset is written. The clock gate (`APB_CLKEN` bits 4 and 5) stays on, because the BSP owns the clock, and the speed field, the own address and the stored parameters are kept. A failing before-hook changes nothing. After a successful call, the operations that return a status, `CheckDevice()` and `Scan()` among them, return `noInit` until the next `SetParameters()`. The destructor turns an initialized port off.

## Slave Mode on ENS 001

Slave mode is verified on the simulator only. No ENS001 board is at hand, so the register sequence is taken from the datasheet (ENS1A Rev 1.3, chapter 12, p.113-126) and has not been run on the part.

- The port cannot hold the bus. `SupportsSlaveHold()` returns `false`, `HoldSlave()` returns `notSupported` everywhere, inside `onSlaveAddressMatch` and outside it, and `ReleaseSlave()` returns `ok` and does nothing.
- `SetParameters` returns `busy` while a listen is armed, since its software reset would stop the listen. After `SetSlaveListen(false)` it is accepted. The reason is the datasheet's SR read: ADDR is cleared by reading SR (p.116-117), and the interrupt must read SR to learn what happened, so the clock cannot stay stretched while software decides.
- Because of that, an `I2cRegisterView` on this port runs only with `CommitInInterrupt = true`.
- The own address goes in `I2C_OAR` bits 7:1 (p.120).
- `StartSlaveListen()` enables ACK, the event and error interrupts (CR2 bits 7 and 6). The buffer interrupt goes on after `onSlaveAddressMatch` returns. `StopSlaveListen()` turns the event, buffer and error interrupts off and clears ACK, in one critical section. A stop inside the address-match callback leaves nothing armed.
- The direction is read from SR TRA (p.124-125) at the address match and stored. `onSlaveStop` and the AF end use the stored direction.
- Callback order: a write is `onSlaveAddressMatch(false)`, `onSlaveRead(byte)` for each byte, `onSlaveStop(false)`, `onSlaveEndTransfer()`. A read is `onSlaveAddressMatch(true)`, `onSlaveWrite()` for each byte, then at the master's NACK (AF) `onSlaveStop(true)` and `onSlaveEndTransfer()` with no error. A repeated START is the next `onSlaveAddressMatch` with no stop before it.
- BERR, ARLO and OVR abort the transfer and report `onError`. The listen stays armed, and the next match is served.
- Each interrupt entry reads SR once. That read clears ADDR, so the entry acts on every flag it shows, in this order: errors (the transfer is aborted and `onError` runs), then the current transfer's data and AF, then STOPF, then ADDR. A byte and a STOP in one entry give the callbacks in that order, and a last byte and a repeated START give the byte before the new match. On a slave, `IrqErrorHandler()` runs the same dispatch, so the vectors may call either one; a second call in the same entry reads what the first left.
- The AF and STOPF clears, and the clears of OVR, ARLO and BERR, are a write to `I2C_STS_CLR`, as the master path does. The write is assumed to clear only the bits written as 1 (write-1-clear). The datasheet marks those bits RC_W0 (p.124-125) without defining the term, so hardware must confirm the write-1-clear and the clears.
- A master start (blocking, asynchronous, probe and scan) returns `busy` while the port is in slave mode.
- A slave without clock stretching (NOSTRETCH, CR1 bit 2, p.121-122) is accepted. The datasheet facts give no timing reason to refuse it. Its timing is not verified. The duty is the application's: with no stretching, a slave transmitter must load each byte before the master clocks it, or the master reads a stale byte.
- The port has no `ResetPeripheral()` or `RecoverBus()`, so there is no reset path to keep a listen across.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static AI2c i2c1;
};

// Bsp.cpp
AI2c Bsp::i2c1 = { I2C1, SystemCoreClock };

void Bsp::InitAdapterPeripheryEvents() {
    i2c1.beforePeripheryInitialization = []() {
        LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_I2C1);

        AGpio::AlternateOpenDrainInit({ GPIOB, 6, 6, AGpio::Pull::Up, AGpio::Speed::VeryHigh }); // SCL
        AGpio::AlternateOpenDrainInit({ GPIOB, 7, 6, AGpio::Pull::Up, AGpio::Speed::VeryHigh }); // SDA

        NVIC_SetPriority(I2C1_IRQn, 1);
        NVIC_EnableIRQ(I2C1_IRQn);

        return ResultStatus::ok;
    };
}

// DeviceIrq.cpp — I2C uses two IRQ lines
void I2C1_IRQHandler() {
    Bsp::i2c1.IrqEventHandler();
    Bsp::i2c1.IrqErrorHandler();
}
```

## Usage Example

```cpp
Bsp::i2c1.SetParameters({
    .speed = AI2c::Speed::Fast,
    .mode = AI2c::Mode::Master
});

// Read WHO_AM_I register from a sensor at address 0x68
Result<uint8> whoAmIResult = Bsp::i2c1.Read<uint8>(0x68, static_cast<uint8>(0x75));
if (whoAmIResult.IsOk()) {
    uint8 whoAmI = whoAmIResult.Value();
}

// Write configuration register
uint8 config = 0x01;
Bsp::i2c1.Write<uint8>(0x68, static_cast<uint8>(0x6B), config);
```
