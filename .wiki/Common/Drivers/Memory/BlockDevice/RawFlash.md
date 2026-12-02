# Raw Flash Block Device

A block device over a raw flash part (see [Raw Flash](../RawFlash/README.md)). It is the adapter a mass storage function or a file system uses on a serial NOR part. The part's erase unit is 4 KB, and the adapter holds one 4 KB write-back buffer.

Header:

- `#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>`

## Attaching

```cpp
#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>

// The part must be initialised first; Attach reads its geometry and sets the block count.
ResultStatus MountFlash(IRawFlash& flash) {
	RawFlashBlockDevice::Config config;
	config.blockSize = 512;
	RawFlashBlockDevice disk(flash, config);
	return disk.Attach();
}
```

`Attach` returns:

| Result | Meaning |
|--------|---------|
| `ok` | The block count is set |
| `noInit` | The part is not initialised (capacity 0) |
| `notSupported` | The part is not byte-addressed, or the block count is 2^32 or more |
| `invalidParameter` | The erase unit is not 4 KB, the program unit does not divide 4 KB, the block size is not allowed, or the part is smaller than one block |

## Block size

The block size is a divisor of the 4 KB unit (512, 1024, 2048 or 4096), or a whole multiple of it up to 64 KiB. Any other size is refused with `invalidParameter`: 1536, 6144 and 131072 among them.

| Block size | How a write reaches the part |
|-----------:|------------------------------|
| 512, 1024, 2048 | Into the 4 KB buffer. A unit is erased and written when a write moves to another unit, or on `Sync`. A write that covers a unit in full does not read it first; a partial write reads the unit once |
| 4096 | Written through: one erase and 16 page programs per block, from the caller's data. No read, no buffer |
| 8192 to 65536 | Written through: each unit of the block is erased once and programmed from the caller's data |

A sequence of 512-byte blocks in one unit costs one erase when it is synced. A unit visited again costs another erase, so a file system that writes its sectors in many small calls pays for each return to a unit.

## Reads and writes

`Read` and `Write` take whole blocks, as `IBlockDevice` does: `invalidParameter` for a size that is not a whole number of blocks, and `outOfRange` past the last block. A read sees the bytes in the buffer before the sync.

`Sync` writes the buffered unit back. The mass storage function calls it on SYNCHRONIZE CACHE, so the data is on the part when the host's sync returns.

```cpp
#include <Drivers/Memory/BlockDevice/RawFlashBlockDevice.h>
#include <array>

// Writes one 512-byte block and makes it durable.
ResultStatus WriteBlock(RawFlashBlockDevice& disk, uint32 block, std::span<const uint8, 512> data) {
	ResultStatus status = disk.Write(block, data);
	if (status != ResultStatus::ok) {
		return status;
	}

	return disk.Sync();
}
```

## Waits

The erase and program waits are the part's datasheet maxima, given in `RawFlashBlockDevice::Config`: `eraseTimeoutMs` (400 for a 4 KB erase) and `programTimeoutMs` (the page program maximum; 3 for the W25Q family and 5 for the W25M512JW, and the caller's to set for a part whose maximum is not read). A timeout returns `timeout` from the call.

## Limits

- A write into a protected region of the part (the block protect bits of the status register) is refused by the part. The sync that writes the unit returns `readOnly`, and that unit's data is dropped; the other units still write. The write that buffered it returned `ok`, so the caller learns of the refusal at the sync.
- `IsReadOnly` returns `ok`: the protection is reported by the refused sync, not by this query.
- The block count is 32-bit. A part of 2^32 blocks or more is refused by `Attach`.
- A power loss during a flush loses the unit in the buffer, and the program in flight. The window is one unit.
