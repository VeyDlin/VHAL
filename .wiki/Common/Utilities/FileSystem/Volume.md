# Volume Probe

Names the file system of a volume from its first sector, so a mount can choose the module itself. The probes are a compile-time list: a build that names only the FAT probe has no exFAT code in it.

Headers:

- `#include <Utilities/FileSystem/Volume/VolumeType.h>`: `FileSystemType`
- `#include <Utilities/FileSystem/Volume/FatBootSectorProbe.h>`: FAT12, FAT16 and FAT32
- `#include <Utilities/FileSystem/Volume/ExFatBootSectorProbe.h>`: exFAT
- `#include <Utilities/FileSystem/Volume/VolumeProbe.h>`: the compile-time list

## Usage

```cpp
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Volume/ExFatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/FatBootSectorProbe.h>
#include <Utilities/FileSystem/Volume/VolumeProbe.h>
#include <array>

FileSystemType WhichFileSystem(IBlockDevice& volume) {
	std::array<uint8, 4096> scratch{};
	FileSystemType type = FileSystemType::unknown;
	VolumeProbe<FatBootSectorProbe, ExFatBootSectorProbe>::Probe(volume, scratch, type);
	return type;
}
```

`Probe` reads the first block of the volume into the scratch span, which must hold at least one block. It returns `ok` with the type, or with `unknown` when no probe recognized the sector; the read error is returned as it is. A block smaller than 512 bytes is `notSupported`, because a boot sector does not fit it, and a scratch span that is too small is `invalidParameter`.

## FAT12, FAT16 and FAT32

The fields are the BPB of Microsoft's FAT32 File System Specification, version 1.03, "Boot Sector and BPB", and the type is the count of clusters of "FAT Type Determination": below 4085 clusters is FAT12, below 65525 is FAT16, and the rest is FAT32. The text at `BS_FilSysType` is informational and is not read.

The probe requires the `0x55 0xAA` signature at bytes 510 and 511, a power-of-two sector size of 512 to 4096 bytes, a power-of-two cluster of at most 128 sectors, a non-zero reserved region, a FAT count of one or two, a non-zero sector count and FAT size, a root entry count that fills whole sectors, a data region of at least one cluster, and a FAT large enough for the clusters it describes. A FAT32 volume must have zero in the 16-bit sector count, the root entry count and the 16-bit FAT size; a FAT12 or FAT16 volume must have a 16-bit FAT size and a root directory. A volume whose sector count is larger than the medium is refused, as the specification says such a volume is damaged.

## Formatting

`Volume<Modules...>::Format<Module>(device, options)` formats the device with a module of the list. The module's options type is the argument, so the probe header does not depend on the module. The FAT module's formatter and its rule are in [FAT File System](Fat.md#formatting).

```cpp
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <Utilities/FileSystem/Fat/FatFileSystem.h>
#include <Utilities/FileSystem/Fat/FatFormat.h>

ResultStatus Format(IBlockDevice& disk) {
	return Volume<FatFileSystem<512>>::Format<FatFileSystem<512>>(disk, FatFormatOptions{});
}
```

A module that is not in the list is a compile error, so a build formats only with what it names.

## exFAT

The probe checks the main boot sector of Microsoft's exFAT specification, 3.1 and Table 4: the jump `EB 76 90` (3.1.1), the name `EXFAT   ` (3.1.2), the zero field at bytes 11 to 63 (3.1.3), the volume length at byte 72 (3.1.5), the sector shift 9 to 12 (3.1.14), the cluster shift (3.1.15), the FAT count of one or two (3.1.16), and the `0xAA55` signature (3.1.20). The volume length must be non-zero and fit the medium.

## Results

| Result | Meaning |
|--------|---------|
| `ok` | A probe read the boot sector; `type` is its answer, `unknown` when none recognized it |
| the read error | The first block could not be read |
| `notSupported` | The block of the medium is smaller than 512 bytes |
| `invalidParameter` | The scratch span is smaller than one block |

## Limits

- FAT12, FAT16, FAT32 and exFAT only. Another file system, or a damaged boot sector, is `unknown`.
- The probe names the file system; it does not mount it. The file system contract is a later step.
- The probe reads sector 0 of the volume it is given. A partitioned card is first sliced with [Partition View](Partition.md), and each partition is probed as a volume.
- The FAT type is the cluster count, not the text of the boot sector, as the FAT specification requires.
