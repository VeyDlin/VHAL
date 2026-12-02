# Flash Bus

The memory bus under a serial flash chip driver. A chip driver describes a transaction, the opcode, the address, the mode bytes, the dummy clocks and the data, and the bus sends it. The driver never sees a pin.

Headers:

- `#include <Drivers/Interface/FlashBus/IFlashBus.h>`: the interface and the transaction
- `#include <Drivers/Interface/FlashBus/SpiFlashBus.h>`: the plain SPI bus over an SPI adapter

## The transaction

`FlashTransaction` holds one command. An absent phase has zero bytes or zero cycles, and its lines are `single`:

| Field | Meaning |
|-------|---------|
| `opcode` | The command byte |
| `address`, `addressBytes` | The address, and how many of its bytes are sent (0, 3 or 4) |
| `alternate`, `alternateBytes` | Mode bytes after the address (0 to 4), first byte in bits 31 to 24 |
| `dummyCycles` | Clocks with the data lines idle. A plain SPI bus sends them as `0xFF` bytes, so the count is a multiple of 8 |
| `opcodeLines`, `addressLines`, `alternateLines`, `dataLines` | The line width of each phase |
| `dtr` | Double data rate for the address and data phases |
| `chip` | The chip select on the bus, 0 to `ChipCount() - 1` |

The bus has three calls: `Command` sends a transaction with no data (write enable, erase, reset), `Write` sends one with data, and `Read` sends one and reads back the data.

## The plain SPI bus

`SpiFlashBus<Adapter>` takes the SPI adapter by reference. The adapter is the port's `SPIAdapter`, or any class with `Continuous`, `WriteArray` and `ReadArray`. Each transaction is one chip-select window: the command bytes, then the data.

```cpp
#include <Drivers/Interface/FlashBus/SpiFlashBus.h>

// Reads the JEDEC ID (9Fh) of the part on the bus: three bytes.
template<typename Adapter>
ResultStatus ReadJedecId(Adapter& spi, std::span<uint8, 3> id) {
	SpiFlashBus<Adapter> bus(spi);
	FlashTransaction transaction;
	transaction.opcode = 0x9F;
	return bus.Read(transaction, id);
}
```

The plain bus carries single lines and no double data rate, on one chip:

- A transaction with a wider line, or with double data rate, returns `notSupported` before a byte is sent.
- A chip index other than 0 returns `invalidParameter`.
- An address that does not fit its byte count returns `invalidParameter`, and so does a byte count that is not 0, 3 or 4.
- A dummy count that is not a whole byte returns `notSupported`.

The chip select is released even when the adapter refuses a byte.

## Other buses

A quad or octal bus implements the same interface with its wider lines, and it reports them through `MaxLines()` and `SupportsDtr()`. The chip driver checks a transaction against those before it sends. A memory-mapped bus is a later interface of its own. The OCTOSPI bus is not in this build.
