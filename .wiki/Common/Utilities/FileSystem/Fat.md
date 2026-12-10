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
FatFileSystem<SectorBytes, MaxOpenFiles, MaxOpenDirectories, MaxPathBytes, MaxNameBytes, Writable, CacheFatSector>
```

| Parameter | Default | Meaning |
|-----------|--------:|---------|
| `SectorBytes` | 512 | The largest BPB sector and device block the module holds; a power of two, at least 512 |
| `MaxOpenFiles` | 4 | Open files, 1 to 65535 |
| `MaxOpenDirectories` | 2 | Open directories, 1 to 65535 |
| `MaxPathBytes` | 128 | The longest accepted path in UTF-8 bytes |
| `MaxNameBytes` | 256 | The UTF-8 name buffer of a directory entry |
| `Writable` | true | A false build answers every write call with `readOnly` and has none of the write code |
| `CacheFatSector` | false | Keeps one FAT sector of the first FAT copy in its own buffer, so a walk of a cluster chain reads the medium once per 128 FAT32 clusters (256 FAT16) instead of once per cluster |

With `CacheFatSector` on, the module adds one `SectorBytes` buffer and a sector index. Every write of the cached sector updates the copy or drops it; mount and unmount drop it. The second FAT copy is never served from the cache. With it off, the module has none of that code and no extra RAM.

The module's RAM is one `SectorBytes` buffer, the two tables, a 260-unit long-name buffer and the name buffer. The `Volume` that names it is as large as the largest module of its list, and `sizeof` reports it. The folder's size table gives the cost of the read-only build, the read-write build and the Volume over one FAT module on a Cortex-M4 and a Cortex-M0+.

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

## Writing

`Open` with `create`, `write`, `truncate` or `append` writes; the other calls are `Rename`, `Remove`, `MakeDirectory` and `RemoveDirectory`. A short name that already is a uniform-case 8.3 name is used as it is; every other name gets an 8.3 alias such as `LONGFI~1.TXT` and the long-name entries that carry the UTF-8 name. A directory grows by one cluster when its slots run out; the fixed root of FAT12 and FAT16 cannot grow and answers `noSpaceLeftOnDevice` when full.

Both FAT copies are written for every FAT change: the first copy's sector is read, changed and written, then the other copies are written from the same sector. FSInfo is a hint only: the module neither trusts nor updates it.

**Power-loss order.** The module writes a new data cluster first, then the FAT entry that links it, and the directory entry that publishes the new size and first cluster last. A shrink updates the directory entry before it frees the chain, and a delete marks the directory entry before it frees the chain. A write cut at any step therefore leaves the file old or new, never pointing at a cluster that the FAT can hand to another file. A cut can leave an allocated cluster that no entry refers to (a leak) and can leave the two FAT copies different; the mount reads the first copy. A rename writes the new entry and then deletes the old, so a cut can leave both names, which share one chain; it never cross-links. The tests cut a write at every step of an append, a truncate, a write into an empty file and a create, mount the image again, and require old or new, no cross-link, and a chain at least as long as the size.

## Malformed volumes

A card can come from anywhere, so a mount checks the BPB before it trusts it: bytes per sector a power of two from 512 to 4096, sectors per cluster a power of two, a non-zero FAT size, reserved sectors and root entry count (the root must fill whole sectors), a FAT count of one or two, a total sector count that fits the medium, and a FAT32 root cluster inside the cluster count. A boot sector that fails one of these is `notRecognized`, and the mount stops before any other structure is read.

At run time, a cluster below 2 or past the cluster count, a free or bad next cluster, a loop that a walk follows for more than the cluster count, a chain shorter than the file size, a directory chain loop, and a write or read into a cluster the chain does not own all return `invalidData`; the walks are bounded by the cluster count, so none loops for ever. An open of a file checks its first cluster: zero for an empty file, and a cluster of the volume for a file with data; the high word of a FAT12 or FAT16 entry is not a cluster. A chain longer than the file size is not walked past the size. A malformed long-name set (an out-of-order or missing entry, a checksum that does not match, an ordinal past 20) is ignored and the short name is used, and a new set starts whenever the 0x40 entry appears; a name longer than the caller's span is cut, NUL-terminated and reported with `nameTruncated`. A delete marks every slot of a long-name set, the first entry included. FSInfo is never trusted. The mount checks that the last cluster's last sector lies inside the volume; after that the data-sector sum is 32-bit, with the power-of-two sectors-per-cluster and sector-to-block factors applied as shifts. A FAT entry is found by its FAT sector and byte in that sector, also with shifts; the only address kept 32-bit is the device block index, bounded against the device. The tests include a seeded mutation run: a valid image, two thousand mutations of the boot sector, the FAT and the directories, and a mount, list, stat, read, write, rename and remove of each result; it runs under the sanitizer configuration on a runner whose compiler has the runtime.

## Limits

- Paths are absolute from the root; `.` and `..` in a path are `invalidParameter`. Directory listings skip the dot entries.
- The full FAT upcase table is not implemented: matching folds ASCII letters only. Non-ASCII names are compared byte for byte.
- A long name is stored in `MaxNameBytes` UTF-8 bytes; a longer non-ASCII name cannot be matched and is reported truncated in a listing.
- The module has no clock: a written entry gets 2020-01-01 00:00:00 as its modification time. A read reports the time that is on the disk.
- FSInfo is ignored, so another driver may read a stale free count after this module writes.
- While a file is open, `Remove`, `Rename`, `RemoveDirectory` of its directory and `Open` with `truncate` return `deviceOrResourceBusy`. The module refuses rather than silently invalidating the handle: the caller sees the busy status and closes the file. A directory that contains an open file cannot be removed or renamed, and an open directory handle blocks the removal of its directory.
- `Fat12ImageBuilder` images mount with `MountOptions::readOnly`.
