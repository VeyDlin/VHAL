# FAT File System

The FAT12, FAT16 and FAT32 module of the [contract](Contract.md), from Microsoft's FAT32 File System Specification, version 1.03. It runs on any `IBlockDevice`: an SD card, a RAM disk, a partition. The boot sector and the layout are the "Boot Sector and BPB" and "FAT Data Structure" chapters; the directory entries and the long names are "FAT Directory Structure" and "FAT Long Directory Entries".

Header: `#include <Utilities/FileSystem/Fat/FatFileSystem.h>`

## Usage

```cpp
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <array>

ResultStatus ReadFirstBytes(IBlockDevice& disk) {
	Volume<FatFileSystem<512>> volume;
	ResultStatus status = volume.Mount(disk);
	if (status != ResultStatus::ok) {
		return status;
	}

	FileHandle file;
	status = volume.Interface().Open("/readme.txt", OpenMode::read, file);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::array<uint8, 16> data{};
	std::size_t bytesRead = 0;
	status = volume.Interface().Read(file, data, bytesRead);
	volume.Interface().Close(file);
	return status;
}
```

## Template parameters

```text
FatFileSystem<SectorBytes, MaxOpenFiles, MaxOpenDirectories, MaxPathBytes, MaxNameBytes, Writable>
```

| Parameter | Default | Meaning |
|-----------|--------:|---------|
| `SectorBytes` | 512 | The largest BPB sector and device block the module holds; a power of two, at least 512 |
| `MaxOpenFiles` | 4 | Open files, 1 to 65535 |
| `MaxOpenDirectories` | 2 | Open directories, 1 to 65535 |
| `MaxPathBytes` | 128 | The longest accepted path in UTF-8 bytes |
| `MaxNameBytes` | 256 | The UTF-8 name buffer of a directory entry |
| `Writable` | true | A false build answers every write call with `readOnly` and has none of the write code |

The module's RAM is one `SectorBytes` buffer, the two tables, a 260-unit long-name buffer and the name buffer. The `Volume` that names it is as large as the largest module of its list, and `sizeof` reports it.

## Mount

`Mount` reads block 0, runs `FatBootSectorProbe`, parses the BPB, and checks the layout: the device block divides the BPB sector, the BPB sector fits `SectorBytes`, the first data sector is inside the volume, and the FAT32 root cluster is valid. A volume that is not FAT is `notRecognized`.

A read-only mount option (`MountOptions::readOnly`) or a medium whose `IsReadOnly()` is `readOnly` makes every write call return `readOnly`. A removed medium (`IsPresent()` false) makes every call return `notReady`, and the handles turn stale after the remount.

## Reading

- `Open` resolves the path a component at a time, matching names case-insensitively with ASCII folding. A long-name entry set is used when its checksum matches the short entry; a mismatch is ignored and the short name is used. Deleted entries, volume labels and the `.` and `..` entries are not returned by a listing.
- Paths are absolute from the root. `.` and `..` in a path are `invalidParameter`.
- `Read` follows the cluster chain, one FAT sector at a time, and a chain may cross a FAT sector. A short read is the end of the file. `Seek` takes the beginning, the current position or the end; a position past the end reads as the end.
- `Stat` reports the type, the size, the attributes and the write date and time, with `hasModifiedTime` set when the date is valid.
- `OpenDirectory` and `ReadDirectory` return one entry per call, the name copied into the caller's span with `nameTruncated` when it does not fit. `notFound` is the end.
- A 512-byte and a 4096-byte sector volume both work: `FatFileSystem<4096>` holds the larger sector, and a 512-byte block divides it.

## Limits (read path)

- Writes, create, truncate, rename, remove and directories are the next step; a write open on a writable mount is `notSupported` until then.
- The full FAT upcase table is not implemented: matching folds ASCII letters only. Non-ASCII names are compared byte for byte.
- A long name is stored in `MaxNameBytes` UTF-8 bytes; a longer non-ASCII name cannot be matched and is reported truncated in a listing.
- `Fat12ImageBuilder` images mount with `MountOptions::readOnly`.
