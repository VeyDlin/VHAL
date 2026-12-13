# File System Contract

One contract for every file system module. An application includes `Contract/` and never a module header; a build links only the modules its compile-time list names.

Headers:

- `#include <Utilities/FileSystem/Contract/FileSystemTypes.h>`: `OpenMode`, the handles, `FileStat`, `DirectoryEntry`, `MountOptions`
- `#include <Utilities/FileSystem/Contract/IFileSystem.h>`: the abstract module interface
- `#include <Utilities/FileSystem/Contract/Volume.h>`: `Volume<Modules...>`, the variant and the mount

## Usage

```cpp
#include <Drivers/Memory/BlockDevice/IBlockDevice.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/FileSystem/Contract/Volume.h>
#include <array>

template<typename Module>
ResultStatus ReadFirstBytes(Volume<Module>& volume) {
	FileHandle file;
	ResultStatus status = volume.Interface().Open("/readme.txt", OpenMode::read, file);
	if (status != ResultStatus::ok) {
		return status;
	}

	std::array<uint8, 32> data{};
	std::size_t bytesRead = 0;
	status = volume.Interface().Read(file, data, bytesRead);
	if (status != ResultStatus::ok) {
		return status;
	}

	return volume.Interface().Close(file);
}
```

## Calls

| Call | Result |
|------|--------|
| `Mount(IBlockDevice&, MountOptions)` | Mounts the first module of the volume's list that recognizes the medium |
| `Unmount()` | Flushes and lets the device go |
| `Type()` | The `FileSystemType` the mount recognized |
| `Open(path, mode, FileHandle&)` | A file handle |
| `Read(handle, span, bytesRead&)` | Bytes read; a short read is the end of the file |
| `Write(handle, span, bytesWritten&)` | Bytes written |
| `Seek(handle, offset, origin, position&)` | The new position |
| `Close(handle)` | Flushes, then closes |
| `Sync(handle)` | Makes the writes durable |
| `Stat(path, FileStat&)` | Type, size, attributes and an optional modification time |
| `OpenDirectory(path, DirectoryHandle&)` / `ReadDirectory(...)` / `CloseDirectory(...)` | One entry per call, the name copied into the caller's span |
| `Rename(from, to)` / `Remove(path)` / `MakeDirectory(path)` / `RemoveDirectory(path)` | The namespace changes |

- A handle is a slot index and a generation. A handle of a closed file answers `badFileNumber`, even when the slot has been reused.
- `ReadDirectory` copies at most `name.size() - 1` bytes and NUL-terminates; `DirectoryEntry::nameTruncated` says the whole name did not fit.
- Paths are UTF-8 with `/` and are valid for the call only.

## The Volume

`Volume<Modules...>` holds a `std::variant` of the listed module objects, so its RAM is the largest module's. `Mount` tries the alternatives in list order; a module that does not recognize the medium returns `notRecognized` and the next is tried. The first `ok` is the mounted module; the interface is `volume.Interface()`.

```text
template<typename... Modules>
class Volume {
public:
	ResultStatus Mount(IBlockDevice& volume, MountOptions options = {});
	ResultStatus Unmount();
	IFileSystem& Interface();
	bool IsMounted() const;
};
```

- A second `Mount` without `Unmount` is `deviceOrResourceBusy`.
- `notRecognized` from every module means the medium is not a file system of the build.
- The variant is the module's state: every buffer is a template parameter of the module, with no arena and no heap.

## Ownership and removal

The Volume refers to its device while mounted; the application keeps the device alive and enforces one owner. Unmount before `MscFunction` exposes the medium. When `IsPresent()` turns false, every call returns `notReady` and handles turn stale; the application unmounts and remounts, and nothing remounts by itself.

## Errors

Device errors pass through as the device's status. A bad format is `notRecognized`. Corruption uses the nearest existing `ResultStatus`. The public set: `ok`, `notRecognized`, `notReady`, `notSupported`, `invalidParameter`, `outOfRange`, `badFileNumber`, `noSuchFileOrDirectory`, `fileExists`, `isDirectory`, `notDirectory`, `directoryNotEmpty`, `noSpaceLeftOnDevice`, `readOnly`, `fileNameTooLong`, `accessError`, `permissionDenied`, `fileTooLarge`, `tooManyOpenFiles`, `ioError`, `crcError`, `powerFailure`, `deviceOrResourceBusy`, `noInit`, `notFound`. A module may return another `ResultStatus` when its cause is exact; the module's page lists it.

## Versions

The contract's version is VHAL's release; a break is in the release notes. Each module's on-disk format is its own: FAT is an external standard, and the key-value store carries its format version in its superblock.
