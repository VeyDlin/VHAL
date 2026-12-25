# SpiAdapter

Abstract adapter for SPI peripherals. Supports master/slave mode, configurable clock polarity/phase, automatic chip select management, and full-duplex synchronous and asynchronous transfers.

Header: `#include <Adapter/SpiAdapter.h>`

## Template Parameter

```cpp
template<typename HandleType>
class SpiAdapter : public IAdapter;
```

`HandleType` — platform-specific SPI register structure.

## Parameters

```cpp
struct Parameters {
    Mode mode = Mode::Master;
    Direction direction = Direction::TxRx;
    ClockPolarity clockPolarity = ClockPolarity::Low;
    ClockPhase clockPhase = ClockPhase::Edge1;
    FirstBit firstBit = FirstBit::Msb;
    uint32 maxSpeedHz = 100;
    GpioAdapter<> *chipSelectPin = nullptr;
    ChipSelect chipSelect = ChipSelect::Low;
};
```

| Field | Options | Default | Description |
|-------|---------|---------|-------------|
| `mode` | `Master`, `Slave` | `Master` | SPI role |
| `direction` | `Tx`, `Rx`, `TxRx` | `TxRx` | Transfer direction |
| `clockPolarity` | `Low`, `High` | `Low` | Clock idle state (CPOL) |
| `clockPhase` | `Edge1`, `Edge2` | `Edge1` | Data sampling edge (CPHA) |
| `firstBit` | `MSB`, `LSB` | `MSB` | Bit transmission order |
| `maxSpeedHz` | any `uint32` | `100` | Maximum SPI clock frequency |
| `chipSelectPin` | `GpioAdapter<>*` | `nullptr` | GPIO pin for software CS (null = no software CS control) |
| `chipSelect` | `Low`, `High` | `Low` | Active level for chip select |

## Enums

| Enum | Values | Description |
|------|--------|-------------|
| `Irq` | `Tx`, `Rx`, `TxRx` | Interrupt source |
| `Error` | `None`, `Overrun`, `ModeFault`, `FrameFormat` | Error types |

## Synchronous API

| Method | Return | Description |
|--------|--------|-------------|
| `Write(DataType data)` | `ResultStatus` | Write a single value (auto CS). The width is the type: a bare `int` is refused at compile time, so write `uint8{0x41}`, a variable of the type, or `Write<int32>(value)` |
| `WriteArray(std::span<const uint8> bytes)` | `ResultStatus` | Write the bytes of a `std::array`, a C array or a span (auto CS). A span longer than 32 bits returns `outOfRange` |
| `WriteArray(DataType* buffer, uint32 size)` | `ResultStatus` | Write an array (auto CS) |
| `Read()` | `Result<DataType>` | Read a single value (auto CS; clocks 0xFF on MOSI) |
| `ReadArray(std::span<uint8> bytes)` | `ResultStatus` | Read `bytes.size()` bytes (auto CS; clocks 0xFF on MOSI) |
| `ReadArray(DataType* buffer, uint32 size)` | `ResultStatus` | Read an array (auto CS; clocks 0xFF on MOSI) |

A C array needs its count, because the count decides the number of bytes: `ReadArray(std::span(buffer))` reads the whole array, and `ReadArray(buffer, 1)` reads one element. `ReadArray(buffer)` with a C array does not compile.
| `WriteRead(DataType data)` | `Result<DataType>` | Full-duplex single value (auto CS) |
| `WriteReadArray(DataType* tx, DataType* rx, uint32 size)` | `ResultStatus` | Full-duplex array (auto CS) |

A read clocks the bus with MOSI held high: every byte received is accompanied by 0xFF on MOSI, because a master receives only while it clocks. A device that watches MOSI while it answers needs that level.

## Asynchronous API

| Method | Return | Description |
|--------|--------|-------------|
| `WriteAsync(DataType& data)` | `ResultStatus` | Non-blocking write of one value (CS asserted, release manually). `data` is a non-const lvalue: a temporary does not compile |
| `WriteArrayAsync(std::span<const uint8> bytes)` | `ResultStatus` | Non-blocking write of the bytes (CS asserted, release manually) |
| `WriteArrayAsync(DataType* buffer, uint32 size)` | `ResultStatus` | Non-blocking array write |
| `ReadAsync(DataType* buffer)` | `ResultStatus` | Non-blocking read |
| `ReadArrayAsync(std::span<uint8> bytes)` | `ResultStatus` | Non-blocking read into the bytes |
| `ReadArrayAsync(DataType* buffer, uint32 size)` | `ResultStatus` | Non-blocking array read. As for `ReadArray`, a C array needs its count: `ReadArrayAsync(std::span(buffer))` or `ReadArrayAsync(buffer, n)` |
| `WriteReadAsync(DataType* tx, DataType* rx)` | `ResultStatus` | Non-blocking full-duplex |
| `WriteReadArrayAsync(DataType* tx, DataType* rx, uint32 size)` | `ResultStatus` | Non-blocking full-duplex array |

**The buffer must live until the transfer ends.** The port keeps the address of the buffer and moves the bytes after the call has returned, in the interrupt or by DMA. The caller keeps every buffer of the call (for `WriteAsync` and `ReadAsync`, the variable `data` or `buffer`) unchanged and alive until the transfer has ended: the complete or error callback. A variable that is local to a function that returns before the transfer ends is a fault.

The asynchronous array calls take at most `SpiAdapter<HandleType>::maxCountedTransferSize` bytes, which is 65535. The ports that run them on interrupts or DMA count the transfer in 16 bits, and the DMA counter is 16 bits too. A longer transfer returns `outOfRange` before anything is started: no chip select, no interrupt enable and no DMA start. The caller splits a longer transfer into several calls, one after another, each waiting for the previous one to finish. The synchronous calls (`WriteArray`, `ReadArray`, `WriteReadArray`) of the STM32 F1, F4 and ENS ports also refuse a longer transfer with `outOfRange`, before the chip select is asserted, and the caller splits it the same way. The ESP32, G0 and G4 synchronous calls take any size.

### Background Byte Write (generic)

These are the portable asynchronous write. A port that can run a write in the background implements them; the others inherit the defaults below, so existing code compiles unchanged.

```cpp
virtual ResultStatus BeginWriteBytes(const uint8 *buffer, uint32 size);
virtual ResultStatus WaitWriteBytes(uint32 timeoutMs);
virtual ResultStatus CheckDmaBuffer(const uint8 *buffer, uint32 size);
```

| Method | Return | Description |
|--------|--------|-------------|
| `BeginWriteBytes(buffer, size)` | `ResultStatus` | Starts writing `size` bytes without waiting for the bus. Chip select is asserted before the first byte and released after the last one, even when the port splits the buffer. Returns `busy` while an earlier `BeginWriteBytes` has not been collected, `outOfRange` when the buffer needs more transfers than the port queues, and `notSupported` on a port without the capability |
| `WaitWriteBytes(timeoutMs)` | `ResultStatus` | Waits for the write started by `BeginWriteBytes`. Returns `ok` when none is in flight (also when none was started), `timeout` when it is still running. `timeoutMs = 0` only polls. `notSupported` on a port without the capability |
| `CheckDmaBuffer(buffer, size)` | `ResultStatus` | Returns `ok` when the port's bus can read the buffer, and `invalidParameter` when it cannot. The default accepts every buffer |

Rules for a caller:

- Keep the buffer unchanged, and do not free it, until `WaitWriteBytes` returns `ok`.
- Do not start another synchronous transfer on the same bus until the write has been collected. The port waits for the write before a synchronous transfer, but the caller must not depend on that to change a line that the write still uses (for example the ST7789 data/command line).
- Call `CheckDmaBuffer` on every buffer that will be passed to `BeginWriteBytes`, once, at initialisation. Do not rely on a later transfer to fail visibly.
- Synchronous calls (`Write`, `WriteArray`, `Read`, ...) keep their behaviour and can be used on any port.

## Configuration & Control

| Method | Return | Description |
|--------|--------|-------------|
| `SetParameters(Parameters val)` | `Result<uint32>` | Apply config. Returns the actual clock in hertz (the bus clock over the prescaler installed). Zero when the port's bus clock is not known |
| `SetClock(uint32 maxSpeedHz)` | `Result<uint32>` | Sets the fastest clock at or below `maxSpeedHz`, with the other parameters unchanged. Returns the clock it set, which can be above the limit when the port reaches no lower one. A `SpiFlashBus` uses it for a transaction's clock limit |
| `ClockHz()` | `uint32` | The clock the last successful `SetParameters` or `SetClock` installed, in hertz. Zero until one has succeeded |
| `SetTimeout(uint32 val)` | `void` | Set timeout for sync operations (ms) |
| `SetTimeout(std::chrono::milliseconds)` | `ResultStatus` | The same in a duration, for example `SetTimeout(200ms)`. A negative duration, or one above 2^32 - 1 ms, returns `invalidParameter` and the timeout stays as it was |
| `Continuous(bool enable)` | `void` | Holds one chip-select window across `WriteArray`, `ReadArray` and `WriteReadArray` until `Continuous(false)`; `BeginWriteBytes` and the asynchronous calls return `busy` inside the window |
| `ChipSelect(bool isSelect)` | `void` | Manually assert/release CS |
| `IrqHandler()` | `void` | Must be called from SPI IRQ handler |
| `AbortReceive()` | `void` | Abort active receive |
| `AbortTransmit()` | `void` | Abort active transmit |
| `AbortAll()` | `void` | Abort all operations |

## Callbacks

| Callback | Type | Description |
|----------|------|-------------|
| `onInterrupt` | `Callback::Function<void(Irq)>` | Called on async TX/RX completion |
| `onError` | `Callback::Function<void(Error)>` | Called on SPI error |

Replace a callback while its interrupt may run with its setter: `SetOnInterrupt(handler)` and `SetOnError(handler)`. See [Changing a callback while its interrupt may run](IAdapter.md#changing-a-callback-while-its-interrupt-may-run).

## ESP32 Port

`ASpi` is `SpiAdapterESP` (`Periphery/Adapter/Port/ESP32/Common/SpiAdapterESP.h`), built on the ESP-IDF SPI master driver. `HandleType` is `void`.

```cpp
ASpi(spi_host_device_t spiHost, int mosi, int miso, int sclk, int cs = -1, uint32 maxTransfer = 4096);
```

- `maxTransfer` is the largest transfer the bus accepts, default 4096 bytes. It is limited by the driver's maximum transaction length for the bus.
- Synchronous transfers larger than the limit are split into chunks automatically. If `cs >= 0` (hardware chip select), the bus is acquired for the whole transfer, so chip select stays asserted across the chunks.
- Two adapters may share one SPI host. The first adapter that initializes the host defines the bus limit; a later adapter keeps its own limit, capped by the bus limit.
- Asynchronous transfers (`WriteAsync`, `ReadAsync`, `WriteReadAsync` and the array variants):
  - Only one transfer is in flight at a time. If the previous one has not finished, the call returns `busy`.
  - Asynchronous transfers are not chunked. A size above the limit returns `outOfRange`.
- `onInterrupt` is called from the ESP-IDF post-transaction callback (interrupt context) when an asynchronous transfer completes. Synchronous transfers do not call it.
- A synchronous call waits for a pending asynchronous transfer first. If it does not finish within the timeout, the call returns `timeout`.
- `Direction::Tx` marks the device as transmit-only. The driver then does not limit the clock to what the read path can sample, which is required above 26.6 MHz on pins routed through the GPIO matrix (for example a 40 MHz display).
- If the device cannot be added (for example an unsupported clock), `SetParameters()` returns `error` and the bus stays allocated until reset; a later `SetParameters()` with valid parameters reuses it.
- `Mode::Slave` returns `ResultStatus::notSupported`.
- Transfers return `noInit` until `SetParameters()` has initialized the device.
- A read sends 0xFF on MOSI for every byte it clocks, through a shared buffer in internal RAM. The ESP-IDF driver loads no TX data when `tx_buffer` is NULL but still enables MOSI in full duplex with a receive buffer, so a NULL buffer would put the unloaded TX FIFO on the line.

### Continuous Window

`Continuous(true)` acquires the bus. Every `WriteArray`, `ReadArray` and `WriteReadArray` until `Continuous(false)` sends its transactions with `SPI_TRANS_CS_KEEP_ACTIVE`, so the device sees one chip-select window across all of them, including a transfer that is split into chunks. The close sends an empty transaction without the flag, which deasserts CS, and then releases the bus. With a GPIO chip select (`cs = -1` and `chipSelectPin` set) the base class asserts and releases the pin, so both wirings hold the same window.

`BeginWriteBytes` and the asynchronous calls own their own window and return `busy` while a `Continuous` window is open. Finish the window first.

### Interrupt Context and IRAM

The post-transaction callback is `SpiAdapterESP::PostTransactionCallback`, a static member without `IRAM_ATTR`. The ESP-IDF documentation says the callback "should be in IRAM for best performance" and may crash during flash operation "when the driver is initialized with ESP_INTR_FLAG_IRAM" (`spi_master.h`, `post_cb`). The port does not set that flag, and it leaves `spi_bus_config_t::intr_flags` at 0, so the ISR is disabled during flash operations and the callback never runs with the flash cache off. The ESP-IDF guide says the same in its "Transferring Speed" section: "the ISR is disabled during flash operation by default. To keep sending transactions during flash operations, enable CONFIG_SPI_MASTER_ISR_IN_IRAM and set ESP_INTR_FLAG_IRAM in the member spi_bus_config_t::intr_flags" (`docs/en/api-reference/peripherals/spi_master.rst`).

`IRAM_ATTR` was removed because an in-class IRAM function fails to link at `-O2` with `dangerous relocation: l32r: literal placed after use`. If a future change sets `ESP_INTR_FLAG_IRAM`, the callback and everything it calls (including `CallInterrupt` and the `Callback::Function`) must be placed in IRAM again.

### Performance Notes

- A bus on pins other than the ESP32 IO_MUX pins runs through the GPIO matrix. The IO_MUX pins for SPI2 are CS 15, SCLK 14, MISO 12 and MOSI 13, and `spi_master.rst` says the matrix limits signals to 40 MHz.
- A synchronous transfer of one area of up to the limit costs one driver call, so a pixel write above 4096 bytes is several transfers with chip select held. The display driver should send a whole area with one write (`ST7789::WritePixelBytes`), not per 256 pixels. In the display test the estimated SPI transaction count for a full frame went from 192 to 84 (an estimate from the code, not a bus probe).
- The ESP32 SPI DMA needs the transmit buffer in internal RAM (DRAM). A `static` array in `.bss` qualifies; a PSRAM buffer does not.
- `BeginWriteBytes` takes a buffer of any size up to `maxBulkTransactions` (8) transfers, which is 32 KB at the 4096-byte transfer limit. A 135 x 80 RGB565 band is 21600 bytes and takes six.
- The `WriteByteArrayAsync` path (`WriteArrayAsync` and the other `*Async` calls) is one transfer per call, with no chunking, and asserts chip select for that transfer only outside a `Continuous` window. Use `BeginWriteBytes` for a write that must span several transfers.

### Background Write on ESP32

`BeginWriteBytes` queues the transfers on the ESP-IDF transaction queue. It holds chip select across its own transfers and returns `busy` while a `Continuous` window is open. It works as follows:

- A single transfer is queued with no flags. It needs no bus acquisition.
- Several transfers are queued with `SPI_TRANS_CS_KEEP_ACTIVE` on all but the last, after `spi_device_acquire_bus()`. The bus is released by `WaitWriteBytes` once every transfer has been collected.
- Completion is polled with `spi_device_get_trans_result()`. The transfers carry no user pointer, so the device's post-transaction callback does nothing for them, and no code runs in interrupt context on behalf of this path.
- `WaitWriteBytes(timeoutMs)` gives each transfer that time. `timeoutMs = 0` polls.
- A synchronous transfer on the port waits for a background write first, and so does the release in `Deinitialization()`.

## Deinitialization on ESP32

`Deinitialization()` waits for the transfers in flight, closes an open chip-select window, removes the device with `spi_bus_remove_device()`, and frees the bus with `spi_bus_free()` only when this adapter initialized it. `spi_bus_initialize()` returning `ESP_ERR_INVALID_STATE` means another owner holds the bus, and the adapter then leaves it allocated. The device goes before the bus, because the driver refuses to remove a device that holds the bus or has a transaction queued (`components/esp_driver_spi/src/gpspi/spi_master.c`), and `spi_bus_free()` needs the devices gone. A failed remove or free returns `error` and keeps the handle it did not release. The transfer operations, `BeginWriteBytes()`, `WaitWriteBytes()` and `CheckDmaBuffer()` return `noInit` until the next successful `SetParameters()`. The destructor calls `Deinitialization()` only for an initialized adapter.

ESP-IDF documents the chip-select rule (`components/esp_driver_spi/include/driver/spi_master.h`, `spi_device_queue_trans`):

> ESP_ERR_INVALID_ARG if parameter is invalid. This can happen if SPI_TRANS_CS_KEEP_ACTIVE flag is specified while the bus was not acquired (`spi_device_acquire_bus()` should be called first)

and the driver source (`components/esp_driver_spi/src/gpspi/spi_master.c`) rejects the flag when `host->device_acquiring_lock != handle`. The SPI Master guide says the same for back-to-back transactions: "To perform back-to-back transactions with a Device, call the function `spi_device_acquire_bus` before sending transactions and `spi_device_release_bus` after the transactions have been sent" (`docs/en/api-reference/peripherals/spi_master.rst`).

### DMA-Capable Memory

The buffer that `BeginWriteBytes` reads must be in internal RAM. `CheckDmaBuffer` uses `esp_ptr_dma_capable()` on the first and last byte. The ESP-IDF memory guide says of the DMA-capable allocation (`docs/en/api-reference/system/mem_alloc.rst`): "Use the `MALLOC_CAP_DMA` flag to allocate memory which is suitable for use with hardware DMA engines (for example SPI and I2S). This capability flag excludes any external PSRAM."

On the classic ESP32, PSRAM cannot be read by the SPI DMA. The PSRAM DMA feature (`SPI_TRANS_DMA_USE_PSRAM`) is documented only for chips with `SOC_PSRAM_DMA_CAPABLE`, which the ESP32 does not have. A `static` array is placed in internal DRAM unless it is given a PSRAM attribute, so the check passes for the display buffers. The check exists so a misplaced buffer returns `invalidParameter` at initialisation instead of corrupting the screen.

## Deinitialization on G0

`Deinitialization()` aborts the transfers with their interrupts disabled, then resets this SPI alone through its own RCC reset bit (`LL_SPI_DeInit`). The other SPIs and the clock, pins and NVIC line are left to the BSP's `afterPeripheryDeinitialization`. The transfer operations and `SetDataWidth()` return `noInit` until the next successful `SetParameters()`. The destructor calls `Deinitialization()` only for an initialized instance.

## BSP Configuration Example

```cpp
// Bsp.h
class Bsp {
public:
    static ASpi spi1;
    static AGpio spiCS;
};

// Bsp.cpp
ASpi Bsp::spi1 = { SPI1, SystemCoreClock };
AGpio Bsp::spiCS = { GPIOA, 4 };

void Bsp::InitAdapterPeripheryEvents() {
    spi1.beforePeripheryInitialization = []() {
        LL_APB2_GRP1_EnableClock(LL_APB2_GRP1_PERIPH_SPI1);

        AGpio::AlternateInit({ GPIOA, 5, 0, AGpio::Pull::None, AGpio::Speed::VeryHigh }); // SCK
        AGpio::AlternateInit({ GPIOA, 6, 0, AGpio::Pull::None, AGpio::Speed::VeryHigh }); // MISO
        AGpio::AlternateInit({ GPIOA, 7, 0, AGpio::Pull::None, AGpio::Speed::VeryHigh }); // MOSI

        NVIC_SetPriority(SPI1_IRQn, 1);
        NVIC_EnableIRQ(SPI1_IRQn);

        return ResultStatus::ok;
    };
}

// DeviceIrq.cpp
void SPI1_IRQHandler() {
    Bsp::spi1.IrqHandler();
}
```

## Deinitialization on ENS 001

`Deinitialization()` waits until the block is not busy (`FSR` bit 4), as `Initialization()` does before it disables the block. It then ends a running receive and a running transmit through `AbortReceive()` and `AbortTransmit()`, clears all five interrupt enables in `IER`, and clears the SPI enable (`CTRL1` bit 0). The other control bits, the FIFO setting and the stored parameters keep their values; the device header names no reset bit for the block. The clock gate (`APB_CLKEN` bits 2 and 3) stays on, because the BSP owns the clock. The chip-select pin is not changed: its GPIO adapter belongs to the BSP. A failing before-hook changes nothing. After a successful call, the operations that return a status return `noInit` until the next `SetParameters()`. The destructor turns an initialized port off.

## Usage Example

```cpp
// Configure with software chip select
Bsp::spi1.SetParameters({
    .mode = ASpi::Mode::Master,
    .clockPolarity = ASpi::ClockPolarity::Low,
    .clockPhase = ASpi::ClockPhase::Edge1,
    .maxSpeedHz = 1000000,
    .chipSelectPin = &Bsp::spiCS,
    .chipSelect = ASpi::ChipSelect::Low
});

// Write-read (CS auto-managed)
auto result = Bsp::spi1.WriteRead<uint8>(0x75);
if (result.IsOk()) {
    uint8 whoAmI = result.Value();
}

// Multi-transfer with continuous CS
Bsp::spi1.Continuous(true);
Bsp::spi1.Write<uint8>(0x80 | registerAddr);
auto data = Bsp::spi1.Read<uint8>();
Bsp::spi1.Continuous(false);
```
