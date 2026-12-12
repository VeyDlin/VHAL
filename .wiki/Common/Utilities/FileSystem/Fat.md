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
- Paths are absolute from the root. `.` and `..` in a path are `invalidParameter`. A name that is not well-formed UTF-8 (RFC 3629, section 3) is `invalidParameter` when it is created or renamed to, so no entry is written.
- `Read` follows the cluster chain, one FAT sector at a time, and a chain may cross a FAT sector. A short read is the end of the file. `Seek` takes the beginning, the current position or the end; a position past the end reads as the end.
- `Stat` reports the type, the size, the attributes and the write date and time, with `hasModifiedTime` set when the date is valid.
- `OpenDirectory` and `ReadDirectory` return one entry per call, the name copied into the caller's span with `nameTruncated` when it does not fit. `notFound` is the end.
- A 512-byte and a 4096-byte sector volume both work: `FatFileSystem<4096>` holds the larger sector, and a 512-byte block divides it.

## Writing

`Open` with `create`, `write`, `truncate` or `append` writes; the other calls are `Rename`, `Remove`, `MakeDirectory` and `RemoveDirectory`. A short name that already is a uniform-case 8.3 name is used as it is; every other name gets an 8.3 alias such as `LONGFI~1.TXT` and the long-name entries that carry the UTF-8 name. A directory grows by one cluster when its slots run out; the fixed root of FAT12 and FAT16 cannot grow and answers `noSpaceLeftOnDevice` when full.

Both FAT copies are written for every FAT change: the first copy's sector is read, changed and written, then the other copies are written from the same sector. FSInfo (FAT32 only) is kept up to date. At mount the module checks its three signatures and reads the free cluster count and the next free hint; a count above the cluster count, or 0xFFFFFFFF, is unknown. Each allocation and free adjusts a known count in memory, and the module never scans the FAT to find one. `Sync` and `Unmount` write the count and the next free hint to the FSInfo sector only when they changed; an unknown count is written back as 0xFFFFFFFF.

**Power-loss order.** The module writes a new data cluster first, then the FAT entry that links it, and the directory entry that publishes the new size and first cluster last. A shrink updates the directory entry before it frees the chain, and a delete marks the directory entry before it frees the chain. A write cut at any step therefore leaves the file old or new, never pointing at a cluster that the FAT can hand to another file. A cut can leave an allocated cluster that no entry refers to (a leak) and can leave the two FAT copies different; the mount reads the first copy. A rename writes the new entry and then deletes the old, so a cut can leave both names, which share one chain; it never cross-links. The tests cut a write at every step of an append, a truncate, a write into an empty file and a create, mount the image again, and require old or new, no cross-link, and a chain at least as long as the size.

## Formatting

`FatFileSystem<...>::Format(device, options)` writes an empty volume onto a block device, and `Volume<...>::Format<Module>(device, options)` calls it through the module the list names. The formatter is in `Utilities/FileSystem/Fat/FatFormat.h`. It is a static function, not a virtual of `IFileSystem`, so a build that only mounts links none of it.

```cpp
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Fat/FatFormat.h>

ResultStatus FormatAndMount(IBlockDevice& disk) {
	FatFormatOptions options;
	options.volumeLabel = "DATA";
	ResultStatus status = Volume<FatFileSystem<512>>::Format<FatFileSystem<512>>(disk, options);
	if (status != ResultStatus::ok) {
		return status;
	}

	Volume<FatFileSystem<512>> volume;
	return volume.Mount(disk);
}
```

The block size of the device is the sector size: 512, 1024, 2048 or 4096 bytes. Any other size is `invalidParameter`.

| Option | Default | Meaning |
|--------|---------|---------|
| `type` | `automatic` | `fat12`, `fat16` or `fat32`, or automatic by the cluster count (below) |
| `sectorsPerCluster` | 0 | 0 for the smallest cluster size that gives a safe count, or a power of two from 1 to 128 |
| `fatCopies` | 2 | 1 or 2 |
| `rootEntries` | 512 | The fixed root of FAT12 and FAT16: a multiple of the entries in a sector, from 1 to 65535. FAT32 has no fixed root and ignores it, but it is checked |
| `volumeLabel` | empty | At most 11 characters of the 8.3 set. Lower-case letters are upper-cased. Empty writes `NO NAME` in the boot sector and no label entry |
| `volumeSerialNumber` | 0 | The serial number of the boot sector. The formatter has no clock or random source, so the caller gives it |

**The rule.** The formatter tries each cluster size from 1 to 128 sectors, the smallest first. At each size it takes the most clusters the device holds, with the FAT sized for them, and the type that count names: below 4085 clusters FAT12, below 65525 FAT16, else FAT32. A count is used only when it is at least 16 clusters away from each boundary (4085 and 65525), so another driver that counts a little differently agrees on the type. The ranges that are used are:

| Type | Clusters | At one sector per cluster, 512-byte sectors, device blocks |
|------|----------|----------|
| FAT12 | 16 to 4069 | 51 to 4126 |
| FAT16 | 4101 to 65509 | 4168 to 66054 |
| FAT32 | 65541 to 0x0FFFFFF4 | 66599 to 272629780 |

The BPB's total sector count ends at the last cluster, so the mount counts exactly the clusters that were written. The blocks past that count are not touched.

**Refused**, all `invalidParameter` and before the first write: a block size the boot sector does not take, a copy count other than 1 or 2, a root entry count that is zero, too large or does not fill whole sectors, a label that is longer than 11 characters or holds a character outside the set, a cluster size that is not a power of two from 1 to 128, a device with no count in the range of any choice, and a device too small or too large for the requested type at the requested cluster size. A device that refuses a write returns its own error, for example `readOnly`, and the volume is then partly written.

**What it writes.** The boot sector with its BPB and an empty boot code. For FAT32, the FSInfo sector with the true free count and next free cluster, and the backup boot sector and FSInfo sector at 6 and 7. The FAT copies, each with the reserved entries 0 and 1 (and the end-of-chain entry of the root cluster for FAT32) and every other entry zero. The fixed root of FAT12 and FAT16 or the root cluster of FAT32, empty, with a label entry when a label is given. Every sector before the data area is zeroed first, and the root cluster of FAT32 too, so the storage may hold anything before the format.

The layout is the Microsoft FAT32 File System Specification, version 1.03: "Boot Sector and BPB", "FAT Data Structure", "FAT Directory Structure" and "FSInfo Sector Structure". The structures and offsets are those of `FatInternal.h`, which the module reads with.

## Malformed volumes

A card can come from anywhere, so a mount checks the BPB before it trusts it: bytes per sector a power of two from 512 to 4096, sectors per cluster a power of two, a non-zero FAT size, reserved sectors and root entry count (the root must fill whole sectors), a FAT count of one or two, a total sector count that fits the medium, and a FAT32 root cluster inside the cluster count. A boot sector that fails one of these is `notRecognized`, and the mount stops before any other structure is read.

At run time, a cluster below 2 or past the cluster count, a free or bad next cluster, a loop that a walk follows for more than the cluster count, a chain shorter than the file size, a directory chain loop, and a write or read into a cluster the chain does not own all return `invalidData`; the walks are bounded by the cluster count, so none loops for ever. An open of a file checks its first cluster: zero for an empty file, and a cluster of the volume for a file with data; the high word of a FAT12 or FAT16 entry is not a cluster. A chain longer than the file size is not walked past the size. A malformed long-name set (an out-of-order or missing entry, a checksum that does not match, an ordinal past 20) is ignored and the short name is used, and a new set starts whenever the 0x40 entry appears; a name longer than the caller's span is cut, NUL-terminated and reported with `nameTruncated`. A delete marks every slot of a long-name set, the first entry included. FSInfo is never trusted. The mount checks that the last cluster's last sector lies inside the volume; after that the data-sector sum is 32-bit, with the power-of-two sectors-per-cluster and sector-to-block factors applied as shifts. A FAT entry is found by its FAT sector and byte in that sector, also with shifts; the only address kept 32-bit is the device block index, bounded against the device. The tests include a seeded mutation run: a valid image, two thousand mutations of the boot sector, the FAT and the directories, and a mount, list, stat, read, write, rename and remove of each result; it runs under the sanitizer configuration on a runner whose compiler has the runtime.

## Limits

- Paths are absolute from the root; `.` and `..` in a path are `invalidParameter`. Directory listings skip the dot entries.
- The full FAT upcase table is not implemented: matching folds ASCII letters only. Non-ASCII names are compared byte for byte.
- A long name is stored in `MaxNameBytes` UTF-8 bytes; a longer non-ASCII name cannot be matched and is reported truncated in a listing.
- The module has no clock: a written entry gets 2020-01-01 00:00:00 as its modification time. A read reports the time that is on the disk.
- The FSInfo count is exact only while it is known at mount. A volume whose count is unknown keeps it unknown, so a driver reading the count gets 0xFFFFFFFF there. The backup FSInfo sector (sector 7) is not written, so a driver that reads only the backup sees the count from the format.
- While a file is open, `Remove`, `Rename`, `RemoveDirectory` of its directory and `Open` with `truncate` return `deviceOrResourceBusy`. The module refuses rather than silently invalidating the handle: the caller sees the busy status and closes the file. A directory that contains an open file cannot be removed or renamed, and an open directory handle blocks the removal of its directory.
- `Fat12ImageBuilder` images mount with `MountOptions::readOnly`.
