# VUB::FileSystemSource

A file of an `IFileSystem` as the data of a download. It is an `ISource` (see the transfer contracts in `Requests/Transfer.h`), so a
device sends the file with `Send(source, ...)` from a responder's ticket. Header: `Common/Protocols/VUB/Files/FileSystemSource.h`.
Namespace `VUB`. It needs no heap and no exceptions: the module, the handle and the position are its only state. The file system
contract is `Common/Utilities/FileSystem/Contract/IFileSystem.h`; the FAT module is `Utilities/FileSystem/Fat/FatFileSystem.h`.

```cpp
VUB::FileSystemSource source(fileSystem);
if (source.Open("/IMAGE.BIN") != ResultStatus::ok) {
	// missing, a directory, 4 GiB or more, or the module's error
}

responderTicket.Send(source, Status::done);
```

## Contract

- `FileSystemSource(IFileSystem&)` keeps the module. The source is not copyable.
- `Open(path)` closes the file the source had open before. It stats the path, and then:
  - a directory is `isDirectory`;
  - a size of 4 GiB or more is `outOfRange`, because the size of an `ISource` is 32 bits;
  - otherwise it opens the file read-only. A missing file is the module's error (`noSuchFileOrDirectory` on FAT).
  A failed `Open` leaves the source closed.
- `Close()` closes the file. The destructor closes it too. A closed source has size 0.
- `Size()` is the size `Stat` reported at `Open`.
- `Tag()` is the size, XOR the packed modified time (below). A file with no modified time has the tag of its size.
- `Read(offset, bytes)`:
  - a range that leaves the size, or that the file does not fill, is `outOfRange`, as `MemorySource` answers a range it cannot serve.
    A file that shrinks after `Open` gives the short read `outOfRange` too (the PC's `FileSource` gives `ioError` for the same case);
  - a module's error is passed on, except `busy`: a busy part would be asked for again, so the transfer ends with
    `deviceOrResourceBusy` instead;
  - on a source that is not open, `notAvailable`.
- `Crc32()` is the default, `notSupported`: the sender computes the CRC-32 as it sends the parts.

## Reads and seeks

The source keeps the position of the file. A read at that position reads on without a seek, so reads in order never seek. A read at
any other offset seeks first.

A backward read seeks to the start of the file's chain and walks it. On FAT the cluster chain is a linked list in the file
allocation table, so the module reaches a cluster by following the links from the first cluster: a read at offset `n` walks
`n / clusterBytes` links, and a backward read walks from the start again. The cost of a backward read therefore grows with the
offset, and a read in order costs one walk over the file. A transfer sends its parts in order, so it does not pay this cost.

## Tag

The tag is a 32-bit value that changes when the file changes. It is `size ^ packed`, where `packed` is the modified time in the DOS
format of FAT, which is 32 bits:

| Bits | Field | Range |
|---|---|---|
| 31 to 25 | year minus 1980 | 0 to 127 (1980 to 2107); a year outside the range is clamped |
| 24 to 21 | month | 1 to 12 |
| 20 to 16 | day | 1 to 31 |
| 15 to 11 | hour | 0 to 23 |
| 10 to 5 | minute | 0 to 59 |
| 4 to 0 | second divided by 2 | 0 to 29 |

The seconds have a resolution of 2 seconds, as in FAT. A rewritten file gets a new time and so a new tag, and a resumed download
sees the tag it had is different and starts again. The same packing is the modified time of a listing entry in `DirectorySource`.

This packing differs from the PC's `VUB::PC::FileSource`, which folds the 64-bit last-write time of the PC's file system, so the tag
of one file is not the same on the two sides.

## Errors

| Case | Result |
|---|---|
| Missing path | the module's error from `Stat` (`noSuchFileOrDirectory` on FAT) |
| Directory | `isDirectory` |
| Size of 4 GiB or more | `outOfRange` |
| `Read` before `Open`, or after `Close` | `notAvailable` |
| `Read` past the size, or short | `outOfRange` |
| Module error on a read | the module's error |
| Module busy on a read | `deviceOrResourceBusy` |
