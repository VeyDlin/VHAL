# SpiAdapterNRF52

The [SPI adapter](../../../SPIAdapter.md) on the nRF52840 SPIM peripheral (SPI master with EasyDMA), blocking transfers.

Header: `#include <Adapter/Port/Nordic/NRF52/SpiAdapterNRF52.h>`

Class: `SpiAdapterNRF52`. Alias: `ASpi`. The constructor takes the peripheral (`NRF_SPIM0` to `NRF_SPIM3`) and the bus pins, as pin numbers (port * 32 + pin):

```cpp
SpiAdapterNRF52 spi(NRF_SPIM3, SpiAdapterNRF52::Pins{ .sck = 47, .mosi = 43, .miso = 45 });
```

SCK and MOSI are configured as outputs, and MISO as an input, when `SetParameters()` runs. The chip select is a GPIO of the [GPIO adapter](GpioAdapterNRF52), given in `Parameters::chipSelectPin` and driven by the base class in software. The hardware CSN pin is not used, so one chip-select window can hold several transfers (`Continuous(true)`).

## Clocks

The FREQUENCY register offers these clocks. `SetParameters()` installs the fastest one at or below `Parameters::maxSpeedHz` that the instance allows, and returns that clock in hertz.

| Clock | SPIM0, SPIM1, SPIM2 | SPIM3 |
|-------|---------------------|-------|
| 125 kHz, 250 kHz, 500 kHz, 1 MHz, 2 MHz, 4 MHz, 8 MHz | yes | yes |
| 16 MHz, 32 MHz | no | yes |

A limit below 125 kHz installs 125 kHz, and the caller compares the returned clock with its limit. The clock of the last successful `SetParameters()` is `ClockHz()`.

The four SPI modes are the clock polarity and phase: `ClockPolarity::Low` is an idle-low clock (`CPOL` active high), and `ClockPhase::Edge1` samples on the first edge (`CPHA` leading). `FirstBit::LSB` sends the least significant bit first.

## What works

| Method | Notes |
|--------|-------|
| `SetParameters()`, `SetClock()` | Returns the installed clock in hertz. Disables the peripheral, sets the pins, the clock and the mode, then enables it. Slave mode returns `notSupported`. |
| `Write`, `WriteArray`, `Read`, `ReadArray`, `WriteRead`, `WriteReadArray` | Blocking. Any length: a transfer longer than one piece is split. The clock is `0xFF` for a read. |
| `Continuous(true/false)` | Holds chip select across the transfers between the two calls (the base class). |
| `WriteByteArrayAsync` and the other asynchronous calls | `notSupported`. |
| `AbortReceive()`, `AbortTransmit()` | Write TASKS_STOP to the peripheral, and do nothing when it is not set up. Transfers are blocking, so these only take effect when called from another context during a transfer. |
| `Deinitialization()` | Stops and disables the peripheral. The pins are left as they are. |

## Buffers and EasyDMA

EasyDMA reads its transmit buffer, and writes its receive buffer, only in RAM (0x20000000 to 0x3FFFFFFF). The adapter checks each buffer's address range:

- a transmit buffer in RAM is used as it is;
- a transmit buffer outside RAM (flash, for example) is copied into a 1 KB bounce buffer, one piece at a time;
- a receive buffer outside RAM is received into a 1 KB sink and copied out;
- with no transmit buffer, the adapter sends `0xFF` from a 1 KB RAM filler; with no receive buffer, the received bytes go to the sink.

A transfer is split into pieces of at most 1 KB when a bounce buffer, the filler or the sink is used. Only a transfer whose two buffers are both in RAM goes in pieces of up to `0xFFFF` bytes, the 16-bit MAXCNT.

The adapter therefore needs about 3 KB of RAM for its buffers.

## Errata

The MDK's `nrf52_erratas.h` lists the errata numbers and whether each one applies to the nRF52840, but it gives no text for a SPIM3 anomaly. No SPIM3 errata is handled here. Check the nRF52840 errata before a board relies on the 16 MHz and 32 MHz clocks of SPIM3.
