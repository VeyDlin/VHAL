# exFAT File System

The read-only exFAT module of the [contract](Contract.md), written from the exFAT specification (Microsoft, exFAT file system specification, the section numbers below are of that document). It runs on any `IBlockDevice`, and it mounts the volumes that the Windows and Linux formatters write: a removable card, a USB stick, a partition. Every write call returns `readOnly`.

Header: `#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>`

## Usage

```cpp
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <array>

ResultStatus ReadFirstBytes(IBlockDevice& disk) {
	Volume<ExFatFileSystem<512>> volume;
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

Put exFAT with FAT in one `Volume` to mount either: the list is tried in order, and the first module that recognizes the volume mounts it.

```cpp
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/ExFat/ExFatFileSystem.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>

void MountEither() {
	Volume<FatFileSystem<512>, ExFatFileSystem<512>> volume;
	(void)volume;
}
```

## Template parameters

```text
ExFatFileSystem<SectorBytes, MaxOpenFiles, MaxOpenDirectories, MaxPathBytes, MaxNameBytes>
```

- `SectorBytes`: the largest sector the module reads, a power of two from 512 to 4096. A device whose block is larger than this is refused with `notSupported`; a smaller block is read in pieces.
- `MaxOpenFiles`, `MaxOpenDirectories`: the handles the module holds.
- `MaxPathBytes`: the longest path in UTF-8 that `Open` and `Stat` accept.
- `MaxNameBytes`: the longest name in UTF-8 that a listing returns. A longer name is cut, and the entry says so. The name lookup does not use this limit: it compares the whole name in UTF-16.

## Mount

`Mount` reads block 0 and the rest of the main boot region, and it refuses the volume unless each check below holds. The checks run in this order, and the first failure is the result.

| Check | Spec section | Failure |
|-------|--------------|---------|
| Jump, `EXFAT   ` name, zero `MustBeZero` field, signature `0x55 0xAA` | 3.1 | `notRecognized` |
| Sector shift 9 to 12, cluster shift at most 25 minus the sector shift, one or two FATs | 3.1 | `notRecognized` |
| Revision major 1, PercentInUse 0 to 100 or `0xFF` | 3.1 | `notRecognized` |
| Two FATs (TexFAT) | 3.1 | `notSupported` |
| ActiveFat bit of VolumeFlags clear | 3.1.13 | `notRecognized` |
| Device block from 512 bytes to `SectorBytes`, a power of two | | `notSupported` |
| Boot checksum over sectors 0 to 10 (VolumeFlags and PercentInUse excluded), and every checksum entry of sector 11 | 3.4 | `invalidData` |
| Cluster count from 1 to `MaxClusterCount`; the FAT fits before the heap, and the heap fits the volume | 3.1, 4.1, 5.1 | `invalidData` |
| Root first cluster in the heap | 3.1 | `invalidData` |
| Root chain ends within the cluster count (no loop) | 4.1 | `invalidData` |
| Root holds one allocation bitmap, with a length of at least `ceil(ClusterCount / 8)` | 7.1 | `invalidData` |
| Root holds one up-case table, with an even length; the table checksum matches | 7.2.2 | `invalidData` |
| The first 128 units of the up-case table map `a` to `z` to `A` to `Z`, and the table is read at mount | 7.2.5 | `invalidData` |
| Unknown critical entry in the root | 8.2 | `invalidData` |

The volume label (7.3) is optional. An unknown benign entry (8.2) is ignored.

## Reading

`Open`, `Stat`, `OpenDirectory`, `ReadDirectory`, `Read` and `Seek` work on the read-only volume:

- A file set is valid when its set checksum matches (6.3.3), its stream extension and name entries agree (7.6, 7.7), its name hash matches (7.6.4), its valid length is not more than its data length, and its data length fits the heap. A set that fails any check is skipped: the file is not listed and `Open` reports `noSuchFileOrDirectory`. Parsing a set reads only the set's own bytes, so a listing costs the same whatever the length of the files it names.
- A file's FAT chain is checked where a read or a seek walks it, not when the set is parsed (4.1, 6.3.4). `Open` of a file with a damaged chain succeeds, and the read that reaches the damage returns `invalidData`: a free cluster or a bad cluster as the next cluster, or an end-of-chain marker before the clusters the data length needs. A chain that runs past the data length is never walked past it, so the damage beyond the length is not reported.
- A file with `NoFatChain` (6.3.4.2) is contiguous: its clusters are the first cluster plus the index, with no FAT walk. A multi-sector read of a contiguous run reads the device once.
- Bytes past `ValidDataLength` read as zeros, up to `DataLength` (7.6.5).
- A directory is read through its own chain, bounded by the cluster count, so a loop is `invalidData`.

## Names

Names are UTF-16 in the directory. The module up-cases the query with the volume's table, compares the name hash of each set first, and then compares the units. Matching is therefore case-insensitive for every letter the table maps, not only ASCII. A query that is not well-formed UTF-8 (RFC 3629, section 3) is `invalidParameter` before any lookup. The table is not kept in RAM: each unit is read from its sector, with a cached cluster walk, so a lookup costs device reads.

The listing returns each name in UTF-8, decoded from the UTF-16 on the medium. A name that does not fit the caller's buffer is cut, and the entry is marked truncated.

## Malformed volumes

A damaged volume is refused or narrowed, never read past its bounds:

- A damaged main boot region is refused at mount (`invalidData`, or `notRecognized` for a bad signature). The backup region is not read, so a volume whose main region is intact but whose backup is damaged mounts normally.
- A damaged root (a loop, an unknown critical entry) is refused at mount.
- A damaged file set (checksum, name hash, lengths, cluster range) is skipped, so its file is not found, and the rest of the directory stays readable.
- A damaged FAT chain is reported by the read that reaches it, as `invalidData`. `Open` succeeds.
- A loop in a file's FAT chain is not reported when the read walks into it. The walk follows the loop, since the loop never reaches an end-of-chain marker or a bad value, and the cluster-count bound never fires, because the walk is no longer than the data length and the data length cannot need more clusters than the volume has. A loop past the data length is never reached. A loop in the root directory's chain is caught at mount, since the root is read whole.
- Every walk is bounded by the cluster count, so a walk that would not end stops with `invalidData` and does not hang.
- A boot checksum mismatch is `invalidData`, not `notRecognized`. The signature already says the volume is exFAT, so the damage is the more useful answer.

## Size

Measured with `vhal_size` at `-Os`, text in bytes (`.test/size/Size.cmake`):

| Program | cortex-m4 | cortex-m0plus |
|---------|-----------|---------------|
| FAT read-only build (unchanged) | 6368 | 6828 |
| FAT read-write build | 13286 | 14406 |
| Volume over one FAT module | 13378 | 14518 |
| exFAT read-only module | 7448 | 7996 |
| Volume over FAT and exFAT modules | 20278 | 21842 |

The read-write rows grew with the FSInfo upkeep: the mount reads the FSInfo sector, and each allocation and free adjusts the count. Before that change they were 12982 and 13850 for the read-write build, 13058 and 13962 for the volume over one FAT module, and 19974 and 21286 for the volume over both modules.

The FAT-only rows did not change when exFAT was added. A build that does not name the exFAT module links none of its code.

## Limits

- Read only. `Write`, `Rename`, `Remove`, `MakeDirectory` and `RemoveDirectory` return `readOnly`, and no write path exists.
- Two FATs (TexFAT) are refused with `notSupported`.
- The backup boot region is not read, and the free-space bitmap is not consulted for reads: a file's clusters come from its chain or its contiguous run.
- The up-case table is not cached in RAM. Each unit lookup reads a sector; the table is verified once at mount.
- Names are compared whole, but a listing copies at most `MaxNameBytes` of each name.
- The module does not repair a volume: a damaged set is skipped, and a damaged volume is refused.

## Tests

`Common/Utilities/FileSystem/.test/` (run by `./test.cmd FileSystem`):

- `TestExFatFileSystem.cpp` builds volumes with `ExFatImage.h` and checks the mount, the listing, a fragmented file through the FAT, a contiguous file, an empty file, a file whose valid length is shorter than its data length, a nested directory, a long name with non-ASCII letters matched in upper case, the seek and chunked reads, the write calls, 4096-byte sectors, and the timestamp.
- `TestExFatMalformed.cpp` corrupts one structure of a volume at a time and checks the status of each case above.
- `TestExFatMutation.cpp` mounts, lists and reads 3000 seeded single-byte mutations of the boot region, the FAT, the bitmap, the up-case table and the root. It checks that the module never faults and that every write call returns `readOnly`.
- `TestExFatCost.cpp` counts the device reads of a directory listing and a lookup on two volumes that differ only in one file's size, 4 clusters and 2000 clusters. The counts are equal.
- `TestExFatVolume.cpp` checks that the probe tells exFAT from FAT, and that `Volume` over both modules mounts each image with the right module.

The image builder, `.test/ExFatImage.h`, writes the boot region, the checksum, the FAT, the bitmap, the up-case table and the root from the specification. It does not use the module.
