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

The user names the part. `Init` resets the part, reads the three ID bytes its check needs and checks them; `Identify` reads all
eight for a report. The ID bytes, the capacity, the page, the clock limits and the power and reset times come from the datasheet
record of the track.

The data clock is `Config::clockHz`. The clock limits depend on the bus, which says so by `IFlashBus::CanLimitClock()`:

- On a bus that can limit its clock (its adapter has a clock setter), every transfer carries a limit (`FlashTransaction::maxClockHz`).
  The data transfers and the reset carry `clockHz`, so a bus faster than the data clock runs them at the data clock. The Read ID
  transfers carry `min(clockHz, 33 MHz)`, the part's Read ID maximum (33 MHz, the stricter source). The bus must be set to at least
  `Config::clockHz` before `Init`: the driver cannot read the bus clock (`IFlashBus` has no clock query), so a slower bus is not
  detected, and its window bound is then computed for a clock the bus does not run at. This is a precondition the caller keeps.
- On a bus that cannot limit its clock, no transfer carries a limit (`maxClockHz` is 0), and `Init` refuses a `clockHz` above 33 MHz
  with `invalidParameter`. The bus clock is then the caller's statement: the bus must already run at `Config::clockHz` before `Init`,
  and the driver cannot check it. This is the behaviour before the clock limits were added.

`Init` refuses with `invalidParameter` when the clock is above the part's maximum (133 MHz), or when the Read ID window it sends
(seven bytes from Init, twelve from Identify) cannot meet the CE# low maximum at the clock it runs at.

A driver at 133 MHz therefore reads its ID at 33 MHz and moves its data at 133 MHz. The data windows never cross a page, so the
84 MHz limit of a page crossing does not bind (`SpiPsram.h`, the page split in `ChunkBytes`).

`tCEM` is the CE# low pulse width, and the datasheets give it no exemption (AP 16.6 Table 10; ESP 10.5 Table 10-5). The command
termination rule requires every read and write to raise CE# high so the part enters standby and refreshes (AP 9.6; ESP 5.5), and
Read ID is a read, "similar to Fast Read" (AP 12.1; ESP 6.4). Init's three-byte answer is a seven-byte window (four command bytes
and three data bytes): 1.87 us at 33 MHz and 2.24 us at 25 MHz. Identify's eight-byte answer is twelve bytes: 2.91 us at 33 MHz
and 3.84 us at 25 MHz. Reset Enable and Reset are one byte each (0.32 us at 25 MHz), so they never bind at a permitted clock. The
legal clock by grade and call is:

| Grade | tCEM | `Init` (7 bytes) | `Identify` (12 bytes) |
|-------|-----:|-----------------:|----------------------:|
| Extended, and the `Config` default | 3 us | 18.81 to 33 MHz | 32.25 to 33 MHz |
| Standard | 8 us | 7.02 to 33 MHz | 12.04 to 33 MHz |

The 3 us default therefore initialises at 25 MHz; the full eight-byte EID needs `ceMaxUs = 8` at 25 MHz (or a bus at 33 MHz with
the default).

```cpp
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>
#include <span>

// Adapter is the port's SPI adapter, or any class with Continuous, WriteArray and ReadArray. The default 3 us CE# bound lets
// Init read its seven-byte ID window at 25 MHz.
template<typename Adapter>
ResultStatus ReadPattern(Adapter& spi, std::span<uint8> data) {
	SpiFlashBus<Adapter> bus(spi);
	SpiPsram::Config config;
	config.part = &SpiPsramIC::APS6404L;
	config.clockHz = 25'000'000;
	SpiPsram psram(bus, config);

	ResultStatus status = psram.Init();
	if (status != ResultStatus::ok) {
		return status;
	}

	return psram.Read(0x3F0, data);
}
```

`Init` returns `ok` when the three ID bytes are the named part's, `notExist` when the bus answers all `FF` or all `00`,
`notRecognized` when the manufacturer, the known-good-die code or the density is not the part's, and `invalidParameter` for a
configuration refusal.

## Read, write and the two split rules

A read is `0Bh` with a 24-bit address and the eight wait clocks; a write is `02h` with a 24-bit address. The part has no write
enable. Each transfer is one chip-select window, and the driver splits a range at two bounds:

- the 1 KiB page edge, so a window never crosses a page; the part's linear burst may cross only once and only at 84 MHz or less,
  so the split lets the driver run to the part's full clock;
- the CE# low maximum, `Config::ceMaxUs` (tCEM). A data window holds `floor(ceMaxUs * clockKHz / 8000) - 1` bytes on the wire,
  header included; the subtraction is the one-byte margin for the CE# setup and hold times. The read header is 5 bytes (opcode,
  address and the wait byte); the write header is 4. At 25 MHz and 8 us a window is 24 bytes, so a read moves 19 data bytes and a
  write 20. The product `ceMaxUs * clockKHz` must fit 32 bits; a configuration that would overflow it is refused at Init with
  `invalidParameter`, so the window math never needs a 64-bit division.

The Read ID windows cannot be split: Init's seven bytes and Identify's twelve are each checked against tCEM exactly (their clocks
plus the setup and hold times). At 25 MHz and the default 3 us Init fits and Identify does not; `Identify` returns
`invalidParameter` rather than send a window over the bound.

## Reset and identity

`Reset()` sends Reset Enable (`66h`) and Reset (`99h`) in two chip-select windows, as the timing figures of the datasheets show,
then waits the reset time. `Identify()` resets first, because the part reads the ID only after a reset, then sends `9Fh` with a
24-bit address and reads eight bytes: manufacturer `0D`, known-good-die `5D` for a passing die, and the 48-bit EID whose first
three bits are the density (`010` is 64 Mbit). The rest of the EID is unique to the die and is not compared. `Init` reads only the
first three of those bytes (its seven-byte window) and keeps them; `GetIdentity()` returns them without a second read, with the
five unread bytes 0. Identify fills all eight.

```cpp
#include <Drivers/Memory/PSRAM/IC/APS6404L.h>
#include <Drivers/Memory/PSRAM/SpiPsram.h>

// Resets the part and reads its identity; the PSRAM reads the ID only after a reset. The full eight-byte EID is twelve bytes on
// the wire, so at 25 MHz it needs ceMaxUs = 8; Init's seven-byte window fits the default 3 us.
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

## Board check

The F4 demo's `USBCdcPsramF411` target ran on the STM32F411 (MiniF4) with the data at 48 MHz (APB2 96 MHz / 2) and the default
3 us CE# bound. Its flash bus adapter forwards `ClockHz` and `SetClock`, so the bus can limit its clock: each Read ID carries 33 MHz,
and the bus runs it at 24 MHz (/4), then restores 48 MHz. The `psram` command over the USB CDC console printed (three runs, all PASS):

```text
psram setup 0x0 at 48000000
psram cr1 0x344 sr 0x2
psram set 48000000 0x0 at 48000000
psram raw fast 48000000 0D 5D 52
psram set 6000000 0x0 at 6000000
psram raw 6 6000000 0D 5D 52
psram set 48000000 0x0 at 48000000
psram init 0x0
psram id 0D 5D 52
psram capacity 8388608
psram eid 0D 5D 52 D2 70 0B B9 BB
psram 4 KiB at 0x3F0: PASS
psram top 256 at 0x7FFF00: PASS
psram PASS
```

The 4 KiB pattern starts at `0x3F0` and crosses the 1 KiB page edges; the top page is `0x7FFF00`. The "raw fast" line prints the bus
clock, 48 MHz; that read carries the 33 MHz limit and ran at 24 MHz. The 6 MHz raw read used the /16 prescaler. Control register 0x344
has MSTR, BR /2, SPE, SSI and SSM, mode 0. With an adapter that has no clock setter, the driver keeps the bus at or below 33 MHz for
every transfer (see the clock rule above).

## Size

Measured at `-Os` by the probe in `Common/Drivers/Memory/PSRAM/.test/size`. Each row is the cost of its program over a program with
the same entry and no driver, in bytes:

| Program | Cortex-M4 text | Cortex-M4 RAM | Cortex-M0+ text | Cortex-M0+ RAM |
|---------|---------------:|--------------:|----------------:|---------------:|
| `IRandomAccessMemory` alone | -4 | 0 | -12 | 0 |
| `SpiPsram` on the plain bus | 1692 | 400 | 2208 | 400 |

The contract row is at or below the baseline: the stub's range check inlines to less than the baseline's 64-bit add, so the
contract adds no measurable text. The driver row includes the contract and the plain bus; it is smaller than `SpiNor<Address3>`
(3520 bytes of text on Cortex-M4 and 3744 on Cortex-M0+, the NOR rows after the shared read of `IRawFlash` was added), because it
has no erase, status, protection or wait code. The 400 bytes
of RAM is the C runtime's exit path (the stdio table and the heap release), which the virtual destructor of a bus or driver pulls in
once an object of the class is created; the driver object itself is 56 bytes on both CPUs. The driver row moved from 2460/2368 bytes
when Init changed to read three ID bytes: the count parameter of the identity read, the cleared identity and the exact ID-window
check add 96 bytes on Cortex-M4 and 76 on Cortex-M0+. It moved again when the random-access contract became 32-bit (2420/2304, and the sizeof of `SpiPsram` fell from 56 to 44: the
page split is a mask over the power-of-two 1 KiB page), and once more when `CheckConfig`'s time math became 32-bit: the driver row
was 1580/2080 (M4/M0+) until the clock limit of the transfers was added: the field and the clock wrapper of `SpiFlashBus`, which every
bus instance compiles, moved it to 1652/2164, and the data clock as the limit of every transfer (`Opcode`) moved it to 1664/2172, the
current figures, which are 892/272 bytes below the 2556/2444 of the 64-bit form. The bit count is microseconds times kilohertz
divided by 1000, the byte budget is that divided by 8 rounded down, and a product that would overflow 32 bits is refused at Init.
The `__udivmoddi4` (800/398 bytes) and `__aeabi_uldivmod` (48/62) are gone from the image. On M4 the remaining overflow check is
the hardware divide; on M0+ it is the small 32-bit `__aeabi_uidiv`, not a 64-bit helper.

The raw flash rows of the NOR table are unchanged, because `IRawFlash` is not modified by this driver: the raw contract there is
still 192 bytes of text on Cortex-M4 and 284 on Cortex-M0+, with no RAM.
