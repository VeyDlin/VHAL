# Memory Block Device

Two block devices over memory the program already has. `MemoryBlockDevice<BlockSize>` takes a span the caller owns: RAM, a PSRAM window the bus maps into the address space, or any mapped memory. `RandomAccessBlockDevice<BlockSize>` takes a random-access memory: an EEPROM, a FRAM or an SPI PSRAM. Either is an `IBlockDevice`, so any file system module mounts on it (see [FAT File System](../../../../Utilities/FileSystem/Fat.md)).

Headers:

- `#include <Drivers/Memory/BlockDevice/MemoryBlockDevice.h>`: a span as a block device
- `#include <Drivers/Memory/BlockDevice/RandomAccessBlockDevice.h>`: a random-access memory as a block device

## Using It

```cpp
#include <Drivers/Memory/BlockDevice/MemoryBlockDevice.h>
#include <Drivers/Memory/BlockDevice/RandomAccessBlockDevice.h>
#include <Drivers/Memory/RandomAccess/MappedMemory.h>
#include <array>

ResultStatus UseSpan() {
	std::array<uint8, 8 * 512 + 100> storage{};
	MemoryBlockDevice<512> disk(storage);
	std::array<uint8, 512> block{};
	return disk.Read(3, block);
}

ResultStatus UseMemory(MappedMemory& memory) {
	RandomAccessBlockDevice<512> disk(memory);
	std::array<uint8, 512> block{};
	return disk.Write(1, block);
}
```

The block size is the template argument. The block count is the span's size over the block size, or the memory's capacity over it. A tail shorter than one block is not part of the device.

## MemoryBlockDevice

- The view does not own the span. The caller keeps the memory alive while the device is used.
- A read or a write is a copy of the requested blocks, so the device needs no driver and no bus.
- `SetReadOnly(bool)` write-protects the device: `Write()` returns `readOnly`, and `IsReadOnly()` returns `readOnly`.
- `SetPresent(bool)` models an ejected medium: `IsPresent()`, `Read()`, `Write()` and `Sync()` return `notExist` while it is false.
- `Sync()` returns `ok` at once: a copy into memory is complete when `Write()` returns.

The memory is a storage policy from `Utilities/Memory/Storage.h`, as `Vector` and `String` choose theirs. `MemoryBlockDevice<BlockSize, Policy, Capacity>` takes `Memory::External` by default: the device holds the caller's span. `Memory::Inside` gives an array of `Capacity` bytes in the object, and the block count is `Capacity` over the block size.

`RamBlockDevice<BlockSize, BlockCount>` is a `MemoryBlockDevice` on `Memory::Inside`, so it has the same methods and no more. The array is the object's only memory: there is no span to it, and `sizeof(RamBlockDevice<512, 128>)` is pinned by a `static_assert` in `TestMemoryBlockDevice.cpp` to its array and two flags.

## RandomAccessBlockDevice

- Block `n` is the bytes from `n * BlockSize`, so a whole-block read or write is one call of the memory.
- The capacity is read once, in the constructor. Initialise the memory before the device is made: a memory whose capacity is 0 until its initialisation gives a device of 0 blocks, and every block access is `outOfRange`.
- The memory's error is returned as it is. A part that is not ready returns `noInit` from the memory, and that reaches the caller.
- The memory has no write-protect or presence query, so `IsReadOnly()` and `IsPresent()` return `ok`. A medium that fails reports through its `Read` or `Write`.
- `Sync()` returns `ok`, because a memory write is complete when it returns.

## Rules

- `Read` and `Write` take whole blocks: `data.size()` that is not a multiple of the block size is `invalidParameter`. A range past the last block is `outOfRange`. Both checks are the shared `CheckRange()` of `IBlockDevice`.
- A call on a medium that is not present returns `notExist`.
- Thread context only, like every `IBlockDevice`.

## Tests

The host tests are in `Common/Drivers/Memory/BlockDevice/.test/TestMemoryBlockDevice.cpp`, run by `./test.cmd BlockDevice`. They check the block count from the span and the memory, the whole-block round trip, the range refusals, the write protection, the presence, the memory's errors passing through, and the address of a block in the memory.
