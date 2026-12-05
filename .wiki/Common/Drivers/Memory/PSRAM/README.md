# Serial PSRAM

A serial PSRAM behind the random-access memory contract (`IRandomAccessMemory`). The part is the AP Memory APS6404L; the same die
is sold as Espressif's ESP-PSRAM64H (3.3 V, 133 MHz) and Lyontek's LY68L6400. The driver runs on the memory bus (`IFlashBus`), so
the same code runs on the plain SPI bus now and on a wider bus later.

Headers:

- `#include <Drivers/Memory/PSRAM/SpiPsram.h>`: the driver and its identity
- `#include <Drivers/Memory/PSRAM/SpiPsramChip.h>`: the description of a part
- `#include <Drivers/Memory/PSRAM/IC/APS6404L.h>`: the part of this build

## The contract

The PSRAM is a byte-addressable memory with no erase, no program unit and no busy state. It implements `IRandomAccessMemory`
(see [Random Access Memory](../RandomAccess/README.md)): `GetCapacity`, `Read` and `Write` over a byte range. It is not an
`IRawFlash`, because that contract promises an erase unit, a program unit and a busy wait, and a PSRAM has none of them. The
block adapter over a raw flash part does not apply; a RAM block device is a separate adapter.

## Naming the part and the clock

The user names the part. `Init` resets the part, reads the ID and checks it against that part; the ID bytes, the capacity, the page,
the clock limits and the power and reset times come from the datasheet record of the track.

The bus clock is `Config::clockHz`, the clock of every transfer, because `IFlashBus` has no call that changes it. `Init` sends the
reset and the Read ID at that clock, so it refuses with `invalidParameter` when the clock is above the Read ID maximum (33 MHz, the
stricter source), above the part's maximum (133 MHz), or when the 12-byte Read ID window cannot meet the CE# low maximum. With the
default `ceMaxUs` of 3 us, the ID window fits only at about 32.3 MHz or more; a 25 MHz bus sets `ceMaxUs` to 8, the standard grade
of the part. The 3 us default is correct for both the standard and the extended grade, so a standard user may raise it.

```cpp
#include <Drivers/Interface/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>
#include <span>

// Adapter is the port's SPI adapter, or any class with Continuous, WriteArray and ReadArray. The bus runs at 25 MHz, so the
// standard grade of the part sets the 8 us CE# bound.
template<typename Adapter>
ResultStatus ReadPattern(Adapter& spi, std::span<uint8> data) {
	SpiFlashBus<Adapter> bus(spi);
	SpiPsram::Config config;
	config.part = &SpiPsramIC::APS6404L;
	config.clockHz = 25'000'000;
	config.ceMaxUs = 8;
	SpiPsram psram(bus, config);

	ResultStatus status = psram.Init();
	if (status != ResultStatus::ok) {
		return status;
	}

	return psram.Read(0x3F0, data);
}
```

`Init` returns `ok` when the ID is the named part's, `notExist` when the bus answers all `FF` or all `00`, `notRecognized` when the
manufacturer, the known-good-die code or the density is not the part's, and `invalidParameter` for a configuration refusal.

## Read, write and the two split rules

A read is `0Bh` with a 24-bit address and the eight wait clocks; a write is `02h` with a 24-bit address. The part has no write
enable. Each transfer is one chip-select window, and the driver splits a range at two bounds:

- the 1 KiB page edge, so a window never crosses a page; the part's linear burst may cross only once and only at 84 MHz or less,
  so the split lets the driver run to the part's full clock;
- the CE# low maximum, `Config::ceMaxUs` (tCEM). A data window holds `floor(ceMaxUs * clockHz / 8e6) - 1` bytes on the wire,
  header included; the subtraction is the one-byte margin for the CE# setup and hold times. The read header is 5 bytes (opcode,
  address and the wait byte); the write header is 4. At 25 MHz and 8 us a window is 24 bytes, so a read moves 19 data bytes and a
  write 20.

The Read ID is the one window that cannot be split: its 12 bytes are checked against tCEM exactly (96 clocks plus the setup and
hold times), which is why the default 3 us needs about 32.3 MHz.

## Reset and identity

`Reset()` sends Reset Enable (`66h`) and Reset (`99h`) in two chip-select windows, as the timing figures of the datasheets show,
then waits the reset time. `Identify()` resets first, because the part reads the ID only after a reset, then sends `9Fh` with a
24-bit address and reads eight bytes: manufacturer `0D`, known-good-die `5D` for a passing die, and the 48-bit EID whose first
three bits are the density (`010` is 64 Mbit). The rest of the EID is unique to the die and is not compared. `Init` keeps the
identity, and `GetIdentity()` returns it without a second read.

```cpp
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>

// Resets the part and reads its identity; the PSRAM reads the ID only after a reset.
template<typename Bus>
ResultStatus CheckPart(Bus& bus) {
	SpiPsram::Config config;
	config.part = &SpiPsramIC::APS6404L;
	config.clockHz = 25'000'000;
	config.ceMaxUs = 8;
	SpiPsram psram(bus, config);

	SpiPsramIdentity identity;
	return psram.Identify(identity);
}
```

## Limits

- The driver reads `0Bh` only; it never sends `03h` (limited to 33 MHz) or a quad command (`EBh`, `38h`, `35h`, `F5h`), and it never
  sends the wrap toggle (`C0h`). The part stays in SPI mode, linear burst. A quad bus can add those opcodes later.
- The part has no erase, no write enable, no status register and no busy bit, so `IRawFlash` is not implemented and there is no
  `WaitReady`.
- A transfer is thread context only. The driver never runs from an interrupt.

## Size

Measured at `-Os` by the probe in `Common/Drivers/Memory/PSRAM/.test/size`. Each row is the cost of its program over a program with
the same entry and no driver, in bytes:

| Program | Cortex-M4 text | Cortex-M4 RAM | Cortex-M0+ text | Cortex-M0+ RAM |
|---------|---------------:|--------------:|----------------:|---------------:|
| `IRandomAccessMemory` alone | -4 | 0 | -12 | 0 |
| `SpiPsram` on the plain bus | 2460 | 400 | 2368 | 400 |

The contract row is at or below the baseline: the stub's range check inlines to less than the baseline's 64-bit add, so the
contract adds no measurable text. The driver row includes the contract and the plain bus; it is smaller than `SpiNor<Address3>`
(3372 bytes of text on Cortex-M4 and 3584 on Cortex-M0+), because it has no erase, status, protection or wait code. The 400 bytes
of RAM is the C runtime's exit path (the stdio table and the heap release), which the virtual destructor of a bus or driver pulls in
once an object of the class is created; the driver object itself is 56 bytes on both CPUs.

The raw flash rows of the NOR table are unchanged, because `IRawFlash` is not modified by this driver: the raw contract there is
still 192 bytes of text on Cortex-M4 and 284 on Cortex-M0+, with no RAM.
