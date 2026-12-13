# EEPROM

A serial EEPROM behind the random-access memory contract, on an I2C bus or on an SPI bus. This page covers the I2C family; the SPI
(25xx and M95) family is on the [SPI EEPROM](SpiEeprom.md) page, beside it. The I2C code has three parts: the chip classes, which give
the geometry and the device address of a chip; `I2cEeprom`, which moves bytes in and out of the device with the page split and the write
cycle; and the helpers of [Random Access Memory](../RandomAccess/Readme.md), `BumpAllocator` and `Record<T>`, which place and read a
typed record in the device. The same helpers serve `SpiEeprom`. A part with no EEPROM of its own, such as the internal flash of the F4,
G0 and G4 families, gets one from the [Flash EEPROM](FlashEeprom.md) page, which emulates it over the key-value store.

Headers:

- `#include <Drivers/Memory/Eeprom/I2cEeprom.h>`: the driver and the `Geometry` of a chip
- `#include <Drivers/Memory/Eeprom/IC/AT24C256C.h>` and `#include <Drivers/Memory/Eeprom/IC/24AA02E48.h>`: the chip classes
- `#include <Drivers/Memory/RandomAccess/BumpAllocator.h>` and `#include <Drivers/Memory/RandomAccess/Record.h>`: placement and a
  typed record, the same for every random-access memory

```cpp
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>

// The port's I2C adapter under the name the driver uses: the three calls of I2cEeprom.
class AI2c {
public:
    ResultStatus CheckDevice(uint8 deviceAddress, uint16 repeat = 1) {
        (void)deviceAddress;
        (void)repeat;
        return ResultStatus::ok;
    }

    ResultStatus ReadByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* readData, uint32 dataSize) {
        (void)device;
        (void)address;
        (void)addressSize;
        for (uint32 index = 0; index < dataSize; index++) {
            readData[index] = 0;
        }
        return ResultStatus::ok;
    }

    ResultStatus WriteByteArray(uint8 device, uint16 address, uint8 addressSize, uint8* writeData, uint32 dataSize) {
        (void)device;
        (void)address;
        (void)addressSize;
        (void)writeData;
        (void)dataSize;
        return ResultStatus::ok;
    }
};

#include <Drivers/Memory/Eeprom/IC/24AA02E48.h>
#include <Drivers/Memory/Eeprom/IC/AT24C256C.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>

struct Settings {
    uint32 value;
};

void SaveSettings(AI2c &i2c, const Settings &value) {
    Eeprom::AT24C256C eeprom(i2c, false, false, false);   // 7-bit address 0x50
    if (eeprom.IsMemoryReady() != ResultStatus::ok) {
        return;
    }

    RandomAccess::BumpAllocator allocator(eeprom, eeprom.GetWritableRange());
    RandomAccess::Record<Settings> settings(allocator);
    if (settings.GetAllocation() != ResultStatus::ok) {
        return;
    }

    settings.Set(value);
    Result<Settings> loaded = settings.Get();
    (void)loaded;
}

void ReadNode(AI2c &i2c) {
    Eeprom::Chip24AA02E48 eeprom(i2c);
    Result<MacAddress> node = eeprom.ReadEui48();
    if (node.IsErr()) {
        return;
    }

    MacAddress address = node.Value();
    (void)address;
}
```

## The contract

`I2cEeprom` implements `IRandomAccessMemory`: `GetCapacity`, `Read` and `Write` over a byte range. The page split, the ACK poll and
the wait for the write cycle are inside `Write`, so a caller of the contract sees one byte-range write.

Three methods are kept beyond the contract, for a caller that needs more than a byte range:

- `IsMemoryReady()`: the contract has no readiness check, and a firmware asks the chip before it uses a layout.
- `GetWritableRange()`: the contract gives the whole capacity; the range names the part that accepts records (byte 0 to the
  permanently protected part, or the whole chip).
- `GetGeometry()`: the capacity, page size, address bytes, write cycle and protected start of the datasheet, for a caller that drives
  the chip itself.

`SetAddress()`, `retry`, `ReadMemory()`, `WriteMemory()` and `GetMemoryAddress()` are removed (see Breaking Changes).

## Chip Classes

| Class | Capacity | Page | Word address | 7-bit address | Write cycle (max) | Writable range |
|-------|----------|------|--------------|---------------|-------------------|----------------|
| `AT24C256C(i2c, a0, a1, a2)` | 32768 bytes | 64 bytes | 2 bytes | `0x50` plus the pins in bits 2:0 | 5 ms | `0` to `32768` |
| `Chip24AA02E48(i2c)` | 256 bytes | 8 bytes | 1 byte | `0x50` | 5 ms | `0` to `0x80` |

The chip classes pass a 7-bit device address to the I2C adapter. The adapter port builds the control byte (`0xA0` for a write at
`0x50`). A class never stores the 8-bit control byte, because the adapter would shift it a second time. The 24AA02E48 has a
permanently write-protected upper half, which its `Geometry` names with `writeProtectedStart = 0x80`, and `GetWritableRange()`
reports it.

Datasheet values used here:

- AT24C256C: 256 Kbit, 64-byte page write, a two-byte word address, and the device address `1010 A2 A1 A0 R/W`. A write cycle takes
  up to 5 ms. A write that crosses the page end rolls over inside the page. Sources: [Microchip device
  addressing](https://onlinedocs.microchip.com/oxy/GUID-FEEC2B39-7B05-43C4-AB92-C76A6F28FB70-en-US-2/GUID-10D69718-8BB5-49ED-90C1-D1FCE55222A8.html)
  and [Microchip page
  write](https://onlinedocs.microchip.com/oxy/GUID-FEEC2B39-7B05-43C4-AB92-C76A6F28FB70-en-US-2/GUID-EE1346FF-A5FE-4EE8-A6E8-B5A41D33EFF3.html).
- 24AA02E48: 2 Kbit, an 8-byte page write (Features, page 1), a one-byte word address, and the A0 to A2 pins are don't cares, so the
  device address is fixed at `0x50` (5.1, page 8). The write cycle is 5 ms maximum (TWC, page 4). The upper half of the array
  (`0x80` to `0xFF`) is permanently write-protected: writes to it are inhibited and reads are not affected (6.3, page 9). Source:
  Microchip 24AA02E48/24AA025E48/24AA02E64/24AA025E64 datasheet, DS20002124J, 2022.

## EUI-48

The 24AA02E48 is programmed at the factory with a six-byte EUI-48 node address in array addresses `0xFA` to `0xFF`, in address
order: `0xFA` holds the first octet (the OUI) and `0xFF` the last (section 9 and Figure 9-2, page 14). `ReadEui48()` reads those six
bytes and returns the tree's `MacAddress`; the `ReadNode` function above shows the call, and `node.Value().bytes[0]` is the first
octet as it is written in the datasheet. A bus error is returned, never a zero address. The EUI-48 lies in the write-protected half, so it is read-only; `ReadEui48()` is the
only access the driver offers to those bytes.

The protected half is not available to records: an allocator over `GetWritableRange()` ends at `0x80`, so a `Record` is never placed
there and a record of the whole 256-byte device is refused at construction with `outOfRange`.

To add a chip, derive from `I2cEeprom` and pass the 7-bit address and a `Geometry` (capacity, page size, address bytes, write cycle in
ms, and a write-protected start when the chip has one) from the datasheet. A geometry the driver cannot address is refused (see
I2cEeprom below).

## Writes

`Write()` refuses a write that touches the permanently write-protected part of the array with `readOnly`, before the bus is called. A
write that starts below the region and crosses into it is refused whole, so no part of it is written. Without the refusal the chip
would ignore the write and still acknowledge it, and the caller would see `ok` for a write that never happened.

`Write()` first waits for the write cycle of an earlier write, so a chip that is still busy is not written to. It then splits the
write at page edges. Each page write is followed by an ACK poll: the driver calls `CheckDevice()` until the chip acknowledges, or
until the write cycle time of the datasheet has passed. The last poll is made at the deadline. A chip that does not answer in time
gives `timeout`, whether it is busy or absent. The limit is checked after each poll, so a port call that blocks for its own timeout
can go past it.

The status of a write is the port's status. The host model returns `nack` at once for a NACK on the write. The STM32 F4 port never
returns `nack`: the status of its address phase is overwritten before it is checked (`WriteByteArray` in `I2cAdapterF4.h`), so an
address NACK can be lost. This is a defect of that port and is not fixed by this driver.

The driver makes one attempt. `Record<T>::Set()` returns the driver's status and does not repeat it; a caller that wants a retry calls
`Write` again.

## I2cEeprom

| Method | Returns | Description |
|--------|---------|-------------|
| `Read(address, data)` | `ResultStatus` | Reads `data.size()` bytes at a byte address. `outOfRange` when the range leaves the capacity |
| `Write(address, data)` | `ResultStatus` | Writes in page-sized pieces, each followed by the write cycle wait. Same range rules, and `readOnly` when the range touches the write-protected part |
| `GetCapacity()` | `uint32` | The capacity of the chip, as the contract reports it |
| `IsMemoryReady()` | `ResultStatus` | `ok` when the chip acknowledges its address |
| `GetWritableRange()` | `MemoryRange` | `0` to the protected start, or the whole capacity when the chip protects nothing |
| `GetGeometry()` | `Geometry` | The capacity, page size, address bytes, write cycle and write-protected start of the chip |

Raw calls take the byte address of the device. An empty call inside the capacity, including one at the capacity, returns `ok` and
does nothing.

Every call checks the chip before the bus is called. The checks, in order:

- `noInit`: no chip is attached.
- `badAddress`: the 7-bit address is `0x80` or more, so an 8-bit control byte such as `0xA0` is never sent.
- `invalidParameter`: a capacity of 0, a capacity above 65536 bytes, a page size of 0, a word-address size other than 1 or 2 bytes,
  or a one-byte word address with more than 256 bytes.

`I2cEeprom` cannot be copied: two copies would hand out the same bytes to two records.

## Records and the layout

`Record<T>` is documented on the [Record](../RandomAccess/Record.md) page. Its address is the next free one of the allocator, and
the allocator's range comes from `GetWritableRange()`:

```text
RandomAccess::BumpAllocator allocator(eeprom, eeprom.GetWritableRange());
RandomAccess::Record<uint32> first(allocator);    // the range start
RandomAccess::Record<uint32> second(allocator);   // after the first
```

The address of each record is set by the order of construction. Reorder the declarations, change the size of one record, or add a
record in the middle, and every later record reads the bytes that belonged to another record. The records have no names and no
version numbers, so the driver cannot detect the change. Until a layout is built at compile time with a header for each record, a
firmware that changes its records must erase or migrate the device itself.

## Address Rule

The I2C adapters take 7-bit device addresses. The driver refuses an address of `0x80` or more with `badAddress` before the bus is
called. The ESP32 port refuses an 8-bit address too. The STM32 F4 port does not check it, and it shifts the value left once more, so
`0xA0` goes out as `0x40`. Pass `0x50` (or `0x50` plus the pins), never the control byte.

## Breaking Changes

These change the API of the driver as it stood before this rework.

- The folder `Memory/24xx` is renamed `Memory/Eeprom`, `Eeprom.h` is renamed `I2cEeprom.h`, and the class `Eeprom` is renamed
  `I2cEeprom`. The test file follows as `TestI2cEeprom.cpp`, and the test label is `EEPROM`.
- `I2cEeprom` implements `IRandomAccessMemory`. `ReadMemory(data, size, address)` and `WriteMemory(data, size, address)` are replaced
  by the contract's `Read(address, data)` and `Write(address, data)`, with 32-bit addresses and spans.
- `GetMemoryAddress()` and the bump pointer inside the driver are removed. Use a `RandomAccess::BumpAllocator` over
  `GetWritableRange()`.
- `SetAddress()`, the `retry` member and the retry loops are removed. The contract and `Record<T>` make one call; a caller repeats a
  failed call.
- `EEPROM::Data<T>` is removed without an alias. Use `RandomAccess::Record<T>`, constructed from a `RandomAccess::BumpAllocator` or
  bound to an address of an `IRandomAccessMemory`.
- `GetWritableRange()` is added. The 24AA02E48 range ends at `0x80`, so its protected half is never used for a record.
- The 24AA02E48 header moves from `<Drivers/Memory/24AA02E48/24AA02E48.h>` to
  `<Drivers/Memory/Eeprom/IC/24AA02E48.h>`, beside the other chip of the family.
- The chip classes have no default constructor, and they pass a 7-bit address with the `0x50` base. They used to pass the 8-bit
  control byte.
- `AT24C256C`: the pin arguments set bits 0 to 2 of the 7-bit address. They used to set bits 1 to 3 of the control byte, which the
  adapter then shifted again.
- `_24AA02E48` is named `Chip24AA02E48`, and its A0 to A2 arguments are removed, because those pins are not connected.

## Tests

`.test` holds host tests (`TestI2cEeprom.cpp`). The shim has a fake I2C bus with a 24xx chip behind it. The chip models the page
wrap, the write cycle with NACK while busy, the 7-bit device address, the capacity and the permanently write-protected part, which
ignores a write as the datasheet says. The tests cover the contract's range rule, the page split, the ACK poll (its probe count and
its timeout), a busy chip at call time, the geometry and address refusals, the EUI-48 read (its address and byte order), and the
write guard: the model ignores a write in the protected part, and the driver refuses at `0x80`, accepts `0x7F`, and refuses a write
that spans the edge whole before the bus is called.

`Record<T>` runs over the EEPROM model and the PSRAM model with the same body (`RecordTests.h`): placement up to the range end, the
refusal after it, `Get` and `Set`, and every comparison through the contract.

Run them with `./test.cmd EEPROM` from the repository root.

## Size

Measured at `-Os` by the probe in `Common/Drivers/Memory/Eeprom/.test/size`. Each row is the cost of its program over a program with
the same entry and no driver, in bytes; the record over a stub memory is the wrapper with no driver. The same table measured the old
form (the driver with `EEPROM::Data<T>`) before this rework:

| Program | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---------|--------:|-------:|---------:|--------:|
| `Eeprom` alone, before | 588 | 400 | 612 | 400 |
| `Eeprom` with `Data<T>`, before | 896 | 400 | 1176 | 400 |
| `I2cEeprom` alone, through the contract | 764 | 400 | 816 | 400 |
| `I2cEeprom` with `Record<T>` | 992 | 400 | 1032 | 400 |
| `Record<T>` over a stub memory | 436 | 0 | 412 | 0 |

The object layout, from the compiler: `AT24C256C` 28 bytes (was 36) and `Record<uint32>` 12 bytes (the same as the old `Data`) on
both CPUs.

The 64-bit contract was measured first: with `uint64` addresses the driver row was 1688/1436 and the record row 1972/1772, and the
symbol list showed `__udivmoddi4` (800 bytes on M4, 398 on M0+), `__aeabi_uldivmod` (48/62) and the clz helpers: the page split's
64-bit `%`. The contract is now 32-bit and the power-of-two page uses a mask, so those helpers are gone and the driver row is
788/840.

What remains over the old 588/612 is 200 bytes on M4 and 228 on M0+, item by item:

- the vtable grows from 16 to 28 bytes (the destructor pair plus `GetCapacity`, `Read`, `Write`): 12 bytes;
- `GetCapacity` is a new 4-byte function;
- `CheckUsable` grows by 6 bytes on M4 and 10 on M0+ for the power-of-two page check that makes the mask safe;
- `Read` (60/64 bytes) and `Write` (164/184) are emitted out of line because the calls are virtual through `IRandomAccessMemory&`;
  the old probe inlined `ReadMemory`/`WriteMemory` with constant arguments into `SizeRun`, which shrinks from 180/196 to 132/148.
  The net is 224 bytes of new functions minus 48 of inlined code, plus the 22/26 above.

The record row's own share (the row minus the driver row) is 228 bytes on M4 and 216 on M0+, against 308/564 for the old `Data`:
the retry loop is gone, and the address is 32-bit, so the object is back to 12 bytes. On M0+ the whole record row, 1056, is below
the old 1176. The stub row, 664/656, is the wrapper, the allocator and a minimal memory without any driver.

The PSRAM row shrinks from 2556/2444 to 2420/2304 (M4/M0+) when its 64-bit address math and the 32-bit page divide leave; its
sizeof falls from 56 to 44. The `IRandomAccessMemory` contract row stays at -4/-12. The remaining `__udivmoddi4` in the PSRAM
image is the pre-existing 64-bit time math of `CheckConfig`, not the contract. The NOR rows do not move: `IRawFlash` 192/284,
`SpiNor<Address3>` 3372/3584.
