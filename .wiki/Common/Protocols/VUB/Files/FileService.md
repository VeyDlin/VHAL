# VUB::FileService

A device helper that serves two commands by name: a list of a directory, which sends its listing, and a get of a file, which sends its
bytes. The bytes go as the transfer of the request ([FileSystemSource](FileSystemSource) and [DirectorySource](DirectorySource)), so a
PC asks for a file and the device streams it at bus speed, with the transfer's gap asks and CRC. Header:
`Common/Protocols/VUB/Files/FileService.h`. Namespace `VUB`. Commands and statuses: `Common/Protocols/VUB/Files/FileCommands.h`.

The listing format a list sends is in [DirectorySource](DirectorySource): the entries back to back, each with flags, size, modified time
and name.

## Declaring the commands

A product declares two commands, one for the list and one for the get. Both take a `FilePathBody` and reply with a `FileStatus`, and both
are downloads. The timeouts of the vendor bulk chain are 1000 ms for the reply and 10000 ms for the ticket.

```cpp
enum class FileCommand : uint8 {
	list = 0x1A,
	get = 0x1B
};


using FileCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<FileCommand::list>()
			.Request<VUB::FilePathBody>()
			.Reply<VUB::FileStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(10000)
		.Command<FileCommand::get>()
			.Request<VUB::FilePathBody>()
			.Reply<VUB::FileStatus>()
			.Download()
			.ReplyTimeoutMs(1000)
			.TicketTimeoutMs(10000);
}>;


using DeviceFileService = VUB::FileService<FileCommands, FileCommand::list, FileCommand::get>;


DeviceFileService fileService;


void OnFileList(VUB::Ticket<FileCommands, FileCommand::list> ticket, const VUB::FilePathBody& body) {
	fileService.OnList(ticket, body);
}


void OnFileGet(VUB::Ticket<FileCommands, FileCommand::get> ticket, const VUB::FilePathBody& body) {
	fileService.OnGet(ticket, body);
}


using FileHandlers = VUB::Handlers<
	VUB::On<FileCommand::list, &OnFileList>,
	VUB::On<FileCommand::get, &OnFileGet>
>;
```

The product gives the handlers to its requests layer, and sets the volume once it is mounted:

```cpp
fileService.SetFileSystem(&fat);   // nullptr when there is no volume
```

The service takes an optional stage for the get's reads: `FileService<...> fileService(readStage);`, where `readStage` is a `std::span<uint8>`
the product owns (see [ReadAheadSource](../Requests/ReadAheadSource)). The get then reads its file through a `ReadAheadSource` over the
stage, so the transfer's parts cost one file read per stage. Without a stage the get reads the file directly. The stage is used by one get at
a time, like the source, so a product with one get running at once needs one stage.

The ids are the product's: the service takes the two commands as template arguments and does not fix their values. A device that does not
serve a command leaves it out of its handler list, and the layer refuses the command as not supported.

## The body

`FilePathBody` is the request body of both commands:

| Field | Type | Meaning |
|---|---|---|
| `path` | `std::array<uint8, FilePathBytes>` | the path bytes, UTF-8 by convention |
| `size` | `uint8` | the length of the path in bytes |

`FilePathBytes` is 128. The body's layout is a Tail (see [Body: The Tail](../Requests/Body#the-tail)): the request carries the path's bytes
and no length prefix, so a short path is a short request.

- `SetFilePath(body, path)` sets the path from a `std::string_view`. It returns false, and leaves the body unchanged, when the path is longer
  than `FilePathBytes`.
- `FilePathView(body)` returns the path as a `std::string_view` over the body's bytes.

The service refuses an empty path and a path with a NUL byte, as `badPath`. It does not check the UTF-8 of the path.

## Statuses

`FileStatus` is the reply of both commands. The final of a request is `done` when the transfer ran to its end, or a status below when the
request was refused or failed. A refusal is a final with no transfer, so the requester's sink is finished with size 0.

| Value | Name | Meaning |
|---|---|---|
| 0 | `done` | a list or a get sent its data; the requester has the final |
| 1 | `notFound` | the path does not exist |
| 2 | `notDirectory` | a list of a path that names a file |
| 3 | `isDirectory` | a get of a path that names a directory |
| 4 | `tooLarge` | the file is 4 GiB or more, or the listing is, or the layer refuses the size |
| 5 | `busy` | a request of the same command is still open, or the layer's transfers are all in use |
| 6 | `noVolume` | no volume is set, or the volume is not ready |
| 7 | `ioError` | any other failure of the module |
| 8 | `badPath` | the path is empty, has a NUL byte, or is longer than the source's bound |

## Error map

An open error of the module is mapped to a status. The map is the same for a list and a get; a list and a get differ only in the sources
they open.

| Module error on open | Status |
|---|---|
| `notFound`, `noSuchFileOrDirectory`, `fileNotExists`, `notExist` | `notFound` |
| `notDirectory` | `notDirectory` (a list of a file) |
| `isDirectory` | `isDirectory` (a get of a directory) |
| `outOfRange`, `fileTooLarge` | `tooLarge` |
| `busy`, `deviceOrResourceBusy`, `textFileBusy`, `resourceLocked` | `busy` |
| `notReady`, `noInit`, `noDetected`, `notAvailable`, `noSuchDevice`, `noSuchDeviceOrAddress` | `noVolume` |
| `invalidParameter`, `invalidArgument`, `fileNameTooLong` | `badPath` |
| any other | `ioError` |

A `Send` that the layer refuses maps busy to `busy`, `invalidParameter` (a source over the layer's largest transfer) to `tooLarge`, and any
other error to `ioError`.

## Busy

The service keeps the ticket of the transfer of each command. A request of a command whose ticket is still open is answered `busy` at once,
and the open transfer goes on. A list and a get are separate, so one of each can run together, if the layer has two transfers.

## Volume

- `SetFileSystem(nullptr)` means no volume: a request answers `noVolume` until a module is set.
- A change of the volume closes the open sources. A transfer that runs on one then ends with the source's read error, `notAvailable`, as a
  source that is not open does.
- The module that was set before must still exist when the volume changes, because the sources close on it. A product that unmounts a
  volume calls `SetFileSystem(nullptr)` first, then unmounts.
- A source of a finished transfer is closed when the next request of its command opens a new one.
- A change of the volume also empties the get's stage, so no read after the change is served from the old file's bytes.

## Limits

- The service holds one source per command and does not queue requests: a second request of a command is answered `busy`.
- The path bound is `FilePathBytes` (the body) and `PathBytes` (the source), the same unless the product changes `PathBytes`.
- The name bound of a listing is `NameBytes` (see [DirectorySource](DirectorySource)).
