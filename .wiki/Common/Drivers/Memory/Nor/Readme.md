# SPI NOR Flash

A serial NOR chip (Winbond W25Q family and the W25M stacked parts) behind the raw flash contract (`IRawFlash`). The driver runs on the memory bus (`IFlashBus`), so the same code runs on the plain SPI bus now and on a quad or octal bus later.

Headers:

- `#include <Drivers/Memory/Nor/SpiNor.h>`: the driver and its address policies
- `#include <Drivers/Memory/Nor/SpiNorChip.h>`: the description of a part
- `#include <Drivers/Memory/Nor/SpiNorSfdp.h>`: `SpiNorSfdp::Discover`, which builds a part from its SFDP table
- `#include <Drivers/Memory/Nor/SpiNorBlockView.h>`: a view of the part with a 32 KB or 64 KB erase unit, for the larger ring store sectors. See [SpiNorBlockView](SpiNorBlockView.md)
- `#include <Drivers/Memory/Nor/IC/W25Q16JV.h>`, `IC/W25Q64JV.h`, `IC/W25Q128JV.h` and `IC/W25M512JW.h`: the parts of this build

## Naming the part

The user names the part. The driver does not guess it from the chip, and `Init` refuses an ID that is neither of the part's two datasheet answers (the IM/JM 70h memory type and the IQ/JQ 40h type):

```cpp
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/IC/W25Q128JV.h>

// Adapter is the port's SPI adapter, or any class with Continuous, WriteArray and ReadArray.
template<typename Adapter>
ResultStatus StartErase(Adapter& spi) {
	SpiFlashBus<Adapter> bus(spi);
	SpiNor<Address3>::Config config;
	config.part = &SpiNorIC::W25Q128JV;
	SpiNor<Address3> flash(bus, config);

	ResultStatus status = flash.Init();
	if (status != ResultStatus::ok) {
		return status;
	}

	return flash.Erase(RawFlashAddress{});
}
```

A part is a `SpiNorChip`: its ID bytes, its capacity, its die count, and the maxima of its operations. A part with no maximum read from its datasheet has a 0 there, and the driver then gives that operation no bound of its own.

`Init` returns:

| Result | Meaning |
|--------|---------|
| `ok` | The ID is the named part's. The geometry is set |
| `notExist` | No part answers (the ID is all `FF` or all `00`) |
| `notRecognized` | A part answers, and its ID is not the named part's |
| `notSupported` | The part is outside the address policy's capacity range |
| `invalidParameter` | No part is named, or the chip index is not on the bus |

## Discovering a part

A part with an SFDP table (JESD216B) can be built from that table, when its entry is not in the build. `SpiNorSfdp::Discover` reads the 9Fh ID and the table (RSFDP, 5Ah), and fills a `SpiNorChip`: the ID, the capacity, the page size, a 4 KB sector, one die, and `sfdp` set to true. A table of 9 DWORDs has no page size, so the page is 256 bytes, the size the driver assumes when the table does not say. A part with another page size in such a table needs its datasheet entry. The user names that chip in `Config::part`, as in the section above, and `Identify` then reports `sfdpPresent` as true.

A discovered part has no operation maxima, because the table's erase and program times are not read. Its chip's maxima are 0, so the user sets `Config::busyTimeoutMs`, which bounds each wait. `Discover` does not wait for a busy part: 9Fh is ignored while a program or erase runs, so call it after power-up or once the part is idle.

`Discover` returns:

| Result | Meaning |
|--------|---------|
| `ok` | The table is one the driver decodes. The chip is filled |
| `notExist` | No part answers 9Fh (the ID is all `FF` or all `00`) |
| `notRecognized` | The table has no SFDP signature, its major revision is not 01h, or it has no basic parameter header |
| `notSupported` | The table is one the driver does not decode: no uniform 4 KB erase with opcode 20h, a capacity above 16 MiB, DWORD 2 bit 31 set, address bytes 10b or 11b, or a basic table shorter than 9 DWORDs |
| `invalidParameter` | The chip index is not on the bus |

A refused table does not touch the chip. The fields come from the Infineon S25FL128L datasheet's table (section 10.1, Table 50 and Table 51), and the 4-byte instruction table and the other encodings are not decoded (issue #135).

```cpp
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/SpiNorChip.h>
#include <Drivers/Memory/Nor/SpiNorSfdp.h>

// Adapter is the port's SPI adapter, or any class with Continuous, WriteArray and ReadArray. The part is built from its table at
// power-up, then named and initialized. The chip must outlive the driver, because the driver keeps its address.
template<typename Adapter>
ResultStatus StartDiscovered(Adapter& spi, SpiNorChip& chip) {
	SpiFlashBus<Adapter> bus(spi);
	ResultStatus status = SpiNorSfdp::Discover(bus, 0, chip);
	if (status != ResultStatus::ok) {
		return status;
	}

	SpiNor<Address3>::Config config;
	config.part = &chip;
	config.busyTimeoutMs = 100;
	SpiNor<Address3> flash(bus, config);
	return flash.Init();
}
```

## Address policies

The policy is a type argument, so a build names only the opcodes it uses:

| Policy | Opcodes | Capacity |
|--------|---------|----------|
| `SpiNor<Address3>` | 3-byte: read 03h, fast read 0Bh, program 02h, sector erase 20h | up to 16 MiB |
| `SpiNor<Address4>` | 4-byte: read 13h, fast read 0Ch, program 12h, sector erase 21h | above 16 MiB, up to 4 GiB |

The driver never switches the address mode (B7h and E9h are not sent) and never writes the extended address register, so the 4-byte opcodes are used on every part above 16 MiB. A 32 KB erase has no 4-byte code on these parts, so `EraseBlock32` returns `notSupported` on `Address4`; `EraseBlock64` uses DCh there.

## Operations

| Method | Starts or does | Ends with |
|--------|----------------|-----------|
| `Read(address, data)` | Fast read of any range inside the part. Waits for a running operation first | Returns when the data is in `data` |
| `Read(uint32 address, data)` (`IReadableMemory`) | The shared read: checks the byte range against the 32-bit capacity, then does `Read(address, data)` at offset 0. `noInit` before `Init` | As `Read(address, data)`, or `outOfRange` |
| `Program(address, data)` | Write enable, then page program. The range must lie inside one 256-byte page. `accessError` in a protected region | `WaitReady` |
| `Erase(address)` | Write enable, then the 4 KB sector erase. The address must start a sector. `accessError` in a protected region | `WaitReady` |
| `EraseBlock32(address)` | Write enable, then the 32 KB block erase (52h). `notSupported` on a 4-byte build. The address must start a block | `WaitReady` |
| `EraseBlock64(address)` | Write enable, then the 64 KB block erase (D8h, or DCh on a 4-byte build). The address must start a block | `WaitReady` |
| `EraseAll()` | The chip erase of a single-die part. `notSupported` on a stacked part; `accessError` while a block protect bit is set | `WaitReady` |
| `SetProtection(status1)` | Write enable, then status register 1 (01h) with the byte, for the block protect bits. `notSupported` on a stacked part or a part with CMP set | the next command waits tW |
| `IsBusy()` | Reads the BUSY bit of the operation the driver started | `false` when none runs |
| `WaitReady(timeoutMs)` | Polls the BUSY bit | `ok`, or `timeout` when the part does not finish in time |

A `Program` or `Erase` returns once the part accepts the command. A caller that must not wait for a long erase polls with `WaitReady(0)` or `IsBusy()`. Every command waits, up to the operation's bound, for the operation the driver started before it, so the part never receives a command while it is busy. `Config::busyTimeoutMs` sets one bound for every operation; 0 uses the part's maximum.

```cpp
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/IC/W25Q128JV.h>
#include <array>

// Erases the sector at zero and programs one page into it. The waits are the part's maxima: 400 ms for a 4 KB erase and 3 ms for
// the page program (the W25Q128JV AC table, 9.6).
template<typename Flash>
ResultStatus EraseAndProgram(Flash& flash, std::span<const uint8> page) {
	ResultStatus status = flash.Erase(RawFlashAddress{});
	if (status != ResultStatus::ok) {
		return status;
	}

	status = flash.WaitReady(400);
	if (status != ResultStatus::ok) {
		return status;
	}

	status = flash.Program(RawFlashAddress{}, page);
	if (status != ResultStatus::ok) {
		return status;
	}

	return flash.WaitReady(3);
}
```

## Stacked parts (die select)

A stacked part such as the W25M512JW has equal dies, each of which is a part of its own. Only one die is active on the bus, and the active die is the one the last `C2h` selected. After power-up and after a reset, die 0 is active.

The driver sends `C2h` with the die index before each access to that die, and it keeps no die state, because the selected die after an MCU reset is not known. A read that crosses a die edge is split into one command per die. A single-die part gets no `C2h`.

```cpp
#include <Drivers/Memory/Nor/SpiNor.h>
#include <Drivers/Memory/Nor/IC/W25M512JW.h>

// The second die of the W25M512JW starts at its die size: 32 MiB of 64 MiB. Its address is the die-local address.
template<typename Adapter>
ResultStatus ReadSecondDie(SpiNor<Address4>& flash, std::span<uint8> data) {
	const uint32 secondDie = 32u * 1024u * 1024u;
	RawFlashAddress address;
	address.unit = secondDie;
	return flash.Read(address, data);
}
```

`EraseAll` on a stacked part is `notSupported`: erase each die's sectors, or erase the active die with `C2h` and the chip-erase command of the part.

## Power and reset

- `PowerDown()` sends B9h. Until `Wake()`, the part ignores every command but the release.
- `Wake()` sends ABh and waits the release time (30 us).
- `Reset()` sends 66h and then 99h, back to back, and waits the reset time (30 us). The part returns to its power-up state, with die 0 active.

## Limits

- The block protect bits (SEC, TB and BP2 to BP0) are read before each program, erase and chip erase. A program or erase that lies in the protected region returns `accessError` and nothing is sent; a chip erase is refused while any block protect bit is set. The region is the datasheet's table for the default CMP = 0 (the W25Q128JV's table, 7.1.15). `SetProtection` writes status register 1 for a caller that sets the bits; the block adapter does not call it. On a stacked part a set protection bit is `notSupported`, since its protection is per die and is not decoded, and `SetProtection` there is `notSupported` too. A part whose CMP bit is set (`Init` reads status register 2) protects the complement of that table, which the driver does not decode, so its writes are `notSupported` and its reads still work.
- `Init` accepts only a named part. The SFDP table (5Ah) is read by `SpiNorSfdp::Discover` alone, so `Identify` reports `sfdpPresent` as true only for a chip that `Discover` built, and a part that is not in the build is either named from its table or `notRecognized`.
- The Winbond JV parts above 16 MiB other than the W25M512JW are not in the table. Each is added with its ID, capacity, die count and maxima read from its datasheet.
- A serial NOR part above 4 GiB is refused by `Init` (`notSupported`).
- Every transaction carries `maxClockHz` zero, so each runs at the bus clock. The part table holds no slow-command maximum (the 9Fh, 05h, 35h and 03h limits are not in it), so the driver sets none: a limit is added only once the table names one, with its datasheet citation. The fast read (0Bh) and the writes run at the bus clock.

## Size

Measured at `-Os` by the probe in `Common/Drivers/Memory/Nor/.test/size`. Each row is the cost of its program over a program with the same entry and no driver, except the `MscFunction` rows, which are over the block adapter row of the same block size, in bytes:

| Program | Cortex-M4 text | Cortex-M4 RAM | Cortex-M0+ text | Cortex-M0+ RAM |
|---------|---------------:|--------------:|----------------:|---------------:|
| Raw contract only (`IRawFlash`) | 200 | 0 | 292 | 0 |
| `SpiNor<Address3>` on the plain bus | 3284 | 0 | 3492 | 0 |
| `SpiNor<Address3>` with the 512 B block adapter | 4176 | 4212 | 4496 | 4212 |
| `SpiNor<Address3>` with the 4096 B block adapter | 4184 | 4212 | 4504 | 4212 |
| `MscFunction<512>` over the 512 B block adapter | 4184 | 736 | 4444 | 736 |
| `MscFunction<4096>` over the 4096 B block adapter | 4192 | 4320 | 4444 | 4320 |
| `SpiNor<Address3>` and `SpiNor<Address4>` | 5056 | 0 | 5176 | 0 |
| `SpiNorSfdp::Discover`, then `SpiNor<Address3>` on the built part | 3940 | 0 | 4116 | 0 |
| One read through `SpiFlashBus`, over the same read with the adapter's calls | 372 | 0 | 380 | 0 |

The shared read of `IReadableMemory` (`GetCapacity` and `Read(uint32, span)`, in `IRawFlash`) adds 96 bytes of text on Cortex-M0+ and 104 on Cortex-M4 to each `SpiNor<Address3>` program, and 104 and 112 to the `SpiNor<Address4>` row. The cause is the two methods and the 32-bit capacity clamp, which the driver's vtable now references. The RAM columns do not move. The raw contract row does not move either: its probe object is called through a known type, so the compiler most likely devirtualises the calls and the vtable is not linked into that image (not checked in the map file). The plain-bus row was 3648 (M0+) and 3416 (M4) before this change; the table above replaces the earlier figures, which were not re-measured on this branch.

The 4-byte policy costs its own instance: the text difference from the `SpiNor<Address3>` row is 1772 bytes on Cortex-M4 and 1680 bytes on Cortex-M0+. The block adapter's RAM is its 4 KB buffer, and the text is its own code. The bus row is the transaction's framing (the checks and the command bytes), which a read written with the adapter's calls does without. A mass storage row is the code and the buffer the function adds to the adapter: its 512-byte or 4 KB data buffer and its state.

The `sizeof` of each RAM object is the same on both CPUs, read at compile time by the probe's `Show<sizeof(T)>` declaration:

| Object | `sizeof` |
|--------|---------:|
| `RawFlashBlockDevice`, block size 512 or 4096 | 4132 |
| `MscFunction<512>` | 736 |
| `MscFunction<4096>` | 4320 |

The driver rows have no RAM: the C runtime's exit path (the stdio table and the heap release) was pulled in by the virtual destructors of the block device and bus interfaces, and those are protected and non-virtual now. The `MscFunction` rows keep it through the USB function's virtual destructor, so their RAM is the 400 bytes of that exit path over the adapter row. The raw contract alone has no such object and no RAM.
