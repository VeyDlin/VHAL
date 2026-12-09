# VUB::DirectorySource

The listing of one directory of an `IFileSystem` as the data of a download. It is an `ISource`, so a device sends the listing with
`Send(source, ...)` like a file. Header: `Common/Protocols/VUB/Files/DirectorySource.h`. Namespace `VUB`, template
`DirectorySource<NameBytes, PathBytes = 128>`:

- `NameBytes` bounds a name. A longer name is cut to `NameBytes` bytes and flagged.
- `PathBytes` bounds the path, which the source keeps to reopen the directory. A longer path is `invalidParameter` in `Open`.

```cpp
VUB::DirectorySource<256> listing(fileSystem);
if (listing.Open("/") != ResultStatus::ok) {
	// missing, not a directory, or the module's error
}

responderTicket.Send(listing, Status::done);
```

## The listing format

The data is the entries back to back, with no header and no trailer. Each entry is:

| Field | Size | Value |
|---|---|---|
| flags | 1 | bit 0 directory, bit 1 name truncated, bit 2 has modified time; the other bits are 0 |
| size | 4 | the entry's size, little-endian uint32; a size of 4 GiB or more is `0xFFFFFFFF` |
| modified time | 4 | the packed time of `FileSystemSource::PackModifiedTime`, little-endian (see FileSystemSource, Tag); 0 without a time |
| name length | 2 | the number of name bytes that follow, little-endian |
| name | name length | the name in UTF-8, cut to `NameBytes` bytes when bit 1 is set |

An entry is 11 bytes and its name. For example, a file `ALPHA.BIN` of 3 bytes with a time is `04 03 00 00 00 00 00 21 50 09 00
ALPHA.BIN`, the flags being 4 (has time), the size 3, the time 0x50210000 (2020-01-01 00:00:00, see the packing in FileSystemSource), the name length 9.

The names are the names the module lists. The entries `.` and `..` are skipped, when the module reports them. The order of the entries
is the order of the module's listing.

## Open, size and CRC

`Open(path)` walks the directory once before it returns. The walk computes the total size of the listing and its CRC-32, with
`Checksum::Crc32IsoHdlc` and the table engine (`With<Checksum::CrcTable>`). After that:

- `Size()` is the total size of the listing;
- `Crc32()` is the CRC-32 of the listing, so the transfer sender does not compute one;
- `Tag()` is the same CRC-32.

The listing is not held in memory. The source keeps the directory handle, the bytes of the current entry (11 bytes and its name), and
where that entry starts in the listing.

## Reads

A read walks the entries and keeps a cursor. A read at or after the start of the current entry walks on from it. A read before the
start of the current entry reopens the directory and walks from the first entry. A transfer's parts are in order, so a transfer walks
the directory once; a backward read walks it again from the start, which costs a pass over the entries before the offset.

`Read` is `outOfRange` for a range past the size. If the directory ends before the size that `Open` computed, the read is
`outOfRange` too. `Read` before `Open`, or after `Close`, is `notAvailable`. A module's error is passed on, and a busy one ends the
transfer as `deviceOrResourceBusy`.

## A directory that changes

The source does not hold the listing, so a change of the directory after `Open` is not seen by the reads. The bytes then differ from
the size and the CRC-32 that `Open` computed. The receiver checks the CRC-32 of the whole transfer, so the transfer fails with a CRC
error when a listing changed. The source does not detect the change itself: a listing is a snapshot from the time of `Open`, and a
new listing needs a new `Open`.

## Handles

The source holds one directory handle at a time. `Open` closes the handle it had, `Close()` closes it, and so does the destructor. The
handle is opened again by a backward read.

## Name cut

A name longer than `NameBytes` is cut to its first `NameBytes` bytes, and the entry has bit 1 set. The cut may split a UTF-8 sequence,
so a receiver that decodes the names checks for that.
