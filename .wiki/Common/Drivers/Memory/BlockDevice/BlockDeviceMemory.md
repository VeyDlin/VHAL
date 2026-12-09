# Block Device Memory

A random-access memory over any `IBlockDevice`. The view reads and writes any byte range of the device, so a consumer of `IRandomAccessMemory` (see [Random Access Memory](../RandomAccess/README.md)) works on a card, a RAM disk or a flash disk. A partial block at either end of a write is read, changed and written back.

Header:

- `#include <Drivers/Memory/BlockDevice/BlockDeviceMemory.h>`

## Using It

```cpp
#include <Drivers/Memory/BlockDevice/BlockDeviceMemory.h>
#include <Drivers/Memory/BlockDevice/RamBlockDevice.h>
#include <array>

ResultStatus SaveSettings() {
	RamBlockDevice<512, 8> disk;
	BlockDeviceMemory<512> memory(disk);
	ResultStatus status = memory.Init();
	if (status != ResultStatus::ok) {
		return status;
	}

	std::array<uint8, 4> value{ 1, 2, 3, 4 };
	return memory.Write(100, value);
}
```

The template argument is the largest block the view accepts. The block buffer is a member of the object, so the view does not allocate; a device with a larger block is refused by `Init`.

## Methods

| Method | Returns | Description |
|--------|---------|-------------|
| `Init()` | `ResultStatus` | Reads the device's block size and block count. `invalidParameter` for a block size of 0 or larger than the template argument; the view is then not initialised |
| `GetCapacity()` | `uint32` | The block count times the block size, clamped to `0xFFFFFFFF`. 0 before a successful `Init` |
| `Read(address, data)` | `ResultStatus` | Reads `data.size()` bytes from `address` |
| `Write(address, data)` | `ResultStatus` | Writes `data.size()` bytes at `address` |

Rules:

- `Read` and `Write` return `noInit` before a successful `Init`, and `outOfRange` for a range past the capacity. A range past the capacity is refused before the device is called, so nothing is written.
- A whole block goes straight between the device and the caller's span, with no extra read. A partial block at either end is read, changed and written (read, modify, write).
- The capacity is a 32-bit value, as the memory contract is. A device larger than 4 GiB is reachable only up to that clamp.
- A device error is returned as it is. A write is a sequence of device calls in address order. When one fails, the calls before it are complete and the bytes after it are not written; the failing call may have written some of its blocks, as the device decides.
- The view has no `Sync()`. A write is durable when the device's own `Sync()` returns `ok`, which the owner of the device calls.
- The view makes no atomicity promise beyond the device. `IBlockDevice` has no query for what a block write keeps on power loss.

## Tests

The host tests are in `Common/Drivers/Memory/BlockDevice/.test/TestBlockDeviceMemory.cpp`, run by `./test.cmd BlockDevice`. They use a RAM disk with 512-byte blocks behind a counting wrapper that counts the blocks each call moves and fails a chosen call.
