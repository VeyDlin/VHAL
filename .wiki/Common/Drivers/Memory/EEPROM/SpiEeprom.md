# SPI EEPROM

A serial EEPROM of the 25xx and M95 families on an SPI bus, behind the random-access memory contract. The memory bus
([`IFlashBus`](../../Bus/FlashBus/README.md)) carries the bytes, so the SPI adapter and its chip-select window are the bus's, not the
driver's. A part file gives the geometry, the write cycle, the block protect table and the clock of each supply range; the driver does
the page split, the write-enable before each write, the status poll after each page, and the block protection check.

Headers:

- `#include <Drivers/Memory/EEPROM/SpiEeprom.h>`: the driver and its `Config`
- `#include <Drivers/Memory/EEPROM/SpiEepromChip.h>`: the part description
- `#include <Drivers/Memory/EEPROM/IC/Microchip25xx040A.h>`, `IC/Microchip25xx256.h` and `IC/STM95M02.h`: the part files
- `#include <Drivers/Bus/FlashBus/SpiFlashBus.h>`: the bus over an SPI adapter

```cpp
#include <VHAL.h>
#include <Drivers/Bus/FlashBus/SpiFlashBus.h>
#include <Drivers/Memory/EEPROM/SpiEeprom.h>
#include <Drivers/Memory/EEPROM/IC/Microchip25xx256.h>
#include <Drivers/Memory/RandomAccess/BumpAllocator.h>
#include <Drivers/Memory/RandomAccess/Record.h>

// The port's SPI adapter under the three calls of the bus: a chip-select window, and the bytes written and read in it.
class SpiAdapter {
public:
    void Continuous(bool enable) {
        (void)enable;
    }

    ResultStatus WriteArray(const uint8* data, uint32 size) {
        (void)data;
        (void)size;
        return ResultStatus::ok;
    }

    ResultStatus ReadArray(uint8* data, uint32 size) {
        for (uint32 index = 0; index < size; index++) {
            data[index] = 0xFF;
        }
        return ResultStatus::ok;
    }
};

struct Settings {
    uint32 value;
};

void SaveSettings(SpiAdapter &spi) {
    SpiFlashBus<SpiAdapter> bus(spi);
    EEPROM::SpiEeprom eeprom(bus, EEPROM::SpiEeprom::Config{ .part = &SpiEepromIC::Microchip25xx256, .supplyMilliVolts = 4500, .clockHz = 10000000 });
    if (eeprom.Init() != ResultStatus::ok) {
        return;
    }

    RandomAccess::BumpAllocator allocator(eeprom, eeprom.GetWritableRange());
    RandomAccess::Record<Settings> settings(allocator);
    if (settings.GetAllocation() != ResultStatus::ok) {
        return;
    }

    settings.Set(Settings{ 1 });
    Result<Settings> loaded = settings.Get();
    (void)loaded;
}
```

## The contract

`SpiEeprom` implements `IRandomAccessMemory`: `GetCapacity`, `Read` and `Write` over a byte range, with 32-bit addresses. Two methods are
kept beyond the contract:

- `Init()`: checks the configuration, waits for a write cycle that is running (a chip left busy by a reset), then reads the block protect
  bits from the status it saw. Until it succeeds, the capacity is 0 and `Read` and `Write` return `noInit`.
- `GetWritableRange()`: from byte 0 to the protected start of the current block protect code, or the whole capacity when nothing is
  protected. An allocator over it never places a record in the protected part.

`SetProtection(code)` is the only call that changes the block protect bits. The driver never changes them on its own.

## Configuration

| Field | Meaning |
|-------|---------|
| `part` | The part file (`SpiEepromChip`) of the chip. Required |
| `supplyMilliVolts` | The board's supply in millivolts. The driver picks the highest range of the part whose minimum is at or below it |
| `clockHz` | The clock the bus runs at. The driver cannot read it |
| `chipIndex` | The chip select on the bus. Init refuses an index at or above `ChipCount()` |

Init refuses a supply of zero and a supply below the first range of the part. A supply above the top range takes the top range. The 25LC
parts are rated from 2.5 V, so a 25LC part is not configured below 2500 mV.

On a bus that can limit its clock (`IFlashBus::CanLimitClock()`), every transaction carries the maximum of the chosen range as its clock
limit, so the bus runs the transaction at the lower of that and its own clock. On a bus that cannot limit its clock, the transactions
carry no limit, and `Init` refuses a `clockHz` above the range maximum.

## Parts

| Part file | Capacity | Page | Address | A8 in opcode | Write cycle (max) | Protected start (BP 00, 01, 10, 11) | Clock at the three supply ranges (lowest first) |
|-----------|----------|------|---------|--------------|-------------------|-------------------------------------|-----------------------|
| `Microchip25xx040A` (25AA040A, 25LC040A) | 512 bytes | 16 bytes | 1 byte | yes | 5 ms | `512`, `0x180`, `0x100`, `0` | 3, 5, 10 MHz |
| `Microchip25xx256` (25AA256, 25LC256) | 32768 bytes | 64 bytes | 2 bytes | no | 5 ms | `32768`, `0x6000`, `0x4000`, `0` | 3, 5, 10 MHz |
| `STM95M02` (M95M02E-F) | 262144 bytes | 256 bytes | 3 bytes | no | 4 ms (3.5 ms rounded up) | `262144`, `0x30000`, `0x20000`, `0` | 5, 10, 16 MHz |

The supply ranges are the datasheet AC tables: the 25xx parts run at 1.8 V to 2.5 V, 2.5 V to 4.5 V and 4.5 V to 5.5 V (the 25LC parts
start at 2.5 V); the M95M02E-F at 1.7 V to 2.5 V, 2.5 V to 4.5 V and 4.5 V to 5.5 V. A part file cites its document number and tables in
its comments. Its values are checked by `TestPartTables`.

Datasheets: Microchip DS20001827J (25AA040A/25LC040A), Microchip DS20001822J (25AA256/25LC256) and STMicroelectronics DS14013 Rev 3
(M95M02E-F).

## Writes

`Write()` refuses a write whose last byte reaches the protected start with `readOnly`, before any bus call. The last byte decides it: a
write that ends one byte before the protected start is written.

`Write()` splits the write at page edges. Before each page it sends WREN, because the write enable latch clears after each write cycle, and
then the WRITE. After each page it polls RDSR until WIP clears, or until the write cycle of the datasheet has passed. Every write cycle
is waited for before the call returns, so a `Write()` sends no status read first. The driver keeps a flag from the WRITE or WRSR that
starts a cycle until a wait sees WIP clear. Only when that flag is still set (the last wait timed out or failed) does `Read()`, `Write()`
or `SetProtection()` poll first. A chip that stays busy past the write cycle gives `timeout`, after one WRITE.

`Read()` sends one READ for the whole range, after a status poll only when the flag is set. A read that is empty and inside the capacity
returns `ok` and sends nothing.

A chip that does not answer may read its status as busy. Then `Init()` returns `timeout` after the write cycle, and nothing is written.

The range rule of the contract applies to both: `outOfRange` for a range that leaves the capacity, before the bus is called.

## Block protection

`SetProtection(code)` sends WREN and WRSR with the code in bits 3:2 and bits 7:4 kept, from the last status the driver saw. It waits for the
write cycle, reads the bits back from that wait's status, and sets the writable range from the bits the chip holds. A code above 3 is `invalidParameter` with no bus call. If the chip kept
the old bits, for example because its write-protect pin is low and bit 7 is set, the result is `readOnly`.

`Init()` takes the bits once. A change by another master is not seen until the next `Init()` or `SetProtection()`.

## Addresses

The address bytes go out most significant first, and the address must fit them. The 25xx040 family sends the low eight bits of the address
and takes bit 8 from bit 3 of the opcode (`READ` 0x03 or 0x0B, `WRITE` 0x02 or 0x0A). A part with a one-byte address and no A8 bit
addresses 256 bytes; `Init` refuses a larger capacity.

## Errors

`Init()` returns `invalidParameter` before any bus call for: a missing part, a chip index at or above `ChipCount()`, a supply range
of zero or below the first supply range, a capacity or page size of 0, a page size that is not a power of two, an address width of 0 or above 3 bytes, an A8 bit with a
two- or three-byte address, a capacity the address cannot reach, a write cycle of 0, a supply range with a clock of 0, a clock of 0, and a
configured clock above the range maximum on a bus that cannot limit its clock.

`SpiEeprom` cannot be copied: two copies would hand out the same bytes to two records.

## Tests

`.test/TestSpiEeprom.cpp` runs the driver over `SimSpiEeprom.h`, a chip model on the SPI window interface, under the real `SpiFlashBus`.
The model counts each rule it enforces: a write without the latch, a command during the write cycle, a write into the protected part, a
WRSR while the pin is low, a window above the datasheet clock. The driver's tests assert that the count stays at zero. The same
`Record<T>` body (`RecordTests.h`) runs over each part.

Run them with `./test.cmd EEPROM` from the repository root.
