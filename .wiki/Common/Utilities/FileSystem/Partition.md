# Partition View

A partition table read from an `IBlockDevice`, and each partition shown as an `IBlockDevice` of its own. The view covers the legacy Master Boot Record (MBR) and the GUID Partition Table (GPT), each a scheme of a compile-time list, so a build that does not name GPT compiles no GPT code.

Headers:

- `#include <Utilities/FileSystem/Partition/PartitionTable.h>`: `PartitionRange` and the fixed `PartitionTable<MaxPartitions>`
- `#include <Utilities/FileSystem/Partition/MbrPartitionScheme.h>`: the MBR scheme
- `#include <Utilities/FileSystem/Partition/PartitionDetector.h>`: the compile-time list
- `#include <Utilities/FileSystem/Partition/PartitionBlockDevice.h>`: one partition as a block device

## Detection

The MBR layout is UEFI Specification 2.10, 5.2.1: the signature `0x55 0xAA` at byte 510 of the first logical block, and four 16-byte records at byte 446, each with the partition type at byte 4, the first LBA at byte 8 and the LBA count at byte 12 (Table 5.1 and Table 5.2; also the MBR article, "Partition tables entries"). A record of type zero or count zero is skipped. A record of type `0xEE` is the protective MBR of a GPT disk (5.2.3, Table 5.4), so the MBR scheme answers `notRecognized` and the next scheme reads the GPT.

The schemes are the template arguments of `PartitionDetector`, tried in order. The first result other than `notRecognized` ends the search; the table is emptied before each scheme, so a scheme that adds entries and then answers `notRecognized` leaves nothing behind.

```cpp
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Partition/MbrPartitionScheme.h>
#include <Utilities/FileSystem/Partition/PartitionDetector.h>
#include <Utilities/FileSystem/Partition/PartitionTable.h>
#include <array>

PartitionTable<4> ReadTable(IBlockDevice& disk) {
	std::array<uint8, 4096> scratch{};
	PartitionTable<4> table;
	PartitionDetector<4, MbrPartitionScheme>::Detect(disk, scratch, table);
	return table;
}
```

`Detect` reads the first block of the medium, so the scratch span holds at least one block. A medium whose block is smaller than 512 bytes is `notSupported`; a scratch span that is too small is `invalidParameter`.

Results:

| Result | Meaning |
|--------|---------|
| `ok` | The scheme recognized its layout; the table holds its partitions |
| `notRecognized` | The first block does not hold this layout, or holds a protective MBR |
| `invalidData` | A record lies past the end of the medium, or two records overlap |
| `filled` | The medium holds more partitions than `MaxPartitions` |
| the read error | The first block could not be read |

## Partition Device

`PartitionBlockDevice` takes a `PartitionRange` and the parent medium, and maps block `n` of the partition to block `firstBlock + n` of the parent. `Attach` checks the range against the parent's geometry before any read:

```cpp
#include <Drivers/Memory/BlockDevice/RamBlockDevice.h>
#include <Utilities/FileSystem/Partition/PartitionBlockDevice.h>
#include <array>

ResultStatus ReadPartition(RamBlockDevice<512, 128>& disk) {
	PartitionBlockDevice partition(disk, {8, 16});
	ResultStatus status = partition.Attach();
	if (status != ResultStatus::ok) {
		return status;
	}

	std::array<uint8, 512> data{};
	return partition.Read(0, data);
}
```

- `Attach` returns `ok`, `invalidParameter` for a range of no blocks, or `outOfRange` when the range does not lie inside the parent.
- The block size is the parent's. The block count is the partition's, and it is 0 until `Attach` succeeds.
- A read or write past the partition's end is `outOfRange` before the parent is called.
- `Sync`, `IsReadOnly` and `IsPresent` are the parent's, so a write-protected or ejected medium behaves as it does directly.

## Limits

- Primary MBR records only. An extended partition (type 0x05, 0x0F or similar) is not followed to its logical partitions.
- A hybrid MBR is read as a GPT disk when it holds a type 0xEE record: the 0xEE record makes the MBR scheme hand over, and the GPT scheme reads the table.
- A partition table is read from the first logical block. A medium that holds a file system with no partition table has no partitions to show; probe the whole medium with [Volume Probe](Volume.md) instead.
