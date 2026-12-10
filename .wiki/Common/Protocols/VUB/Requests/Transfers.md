# VUB::Requests transfers

A transfer carries data past one packet through a command of the requests layer. The layer's section on transfers is in
[VUB::Requests](../Layer/Requests#transfers). This page is the reference: the shapes, the options, the data objects, the results, and the
wire of each packet kind.

Headers: `Common/Protocols/VUB/Requests/Transfer.h` (the data objects, `ResumeAt`), `Requests/Wire.h` (the kinds, codes and layouts),
`Layer/Requests.h` (the options and the handle), `Requests/Ticket.h` (the device's calls), `Requests/Handlers.h` (`Final`).

## Shapes

A command is declared with `.Download()` or `.Upload()`, and its request stays open until the transfer ends. A layer runs transfers only with
`Transfers(n)`, n of at least 1; without it, a command with a transfer is refused at build time.

### Download: the device sends the data

The device is the responder; its handler calls `Send(source, status)` on the ticket. The requester's handle sends the request with a sink.

```cpp
// Device
using ReadTicket = VUB::Ticket<LogCommands, LogCommand::read>;

void OnRead(ReadTicket ticket, const LogRead& body) {
	(void)ticket.Send(logSources[body.which], LogStatus::done);
}

// Requester
VUB::FileSink sink("log0.bin");
link.Send<LogCommand::read>(LogRead{0}, sink);
```

The device's layer is `.Layer<VUB::Requests<LogCommands, Handlers>>().Tickets(1).Transfers(1)`. The requester's is
`.Open(1).Transfers(1)`. The example is the shape of `Common/Protocols/VUB/.test/size/ConfigDownload.cpp` (the requester and responder
roles), which builds both.

### Upload: the requester sends the data

The requester's handle sends the request with a source; the device's handler reads the declared size, then takes the data with a sink.

```cpp
// Device
void OnWrite(WriteTicket ticket, const ImageInfo& info) {
	const VUB::DeclaredUpload declared = ticket.Declared();
	if (info.slot != 0 || declared.size > imageCapacity) {
		(void)ticket.Finish(BootStatus::badSize);
		return;
	}

	(void)ticket.Receive(imageSink, BootStatus::written);
}

// PC
(void)handle.template Send<BootCommand::write, &OnImageFinal>(ImageInfo{0}, imageSource);
```

The shape is that of `Common/Protocols/VUB/.test/size/ConfigUpload.cpp` (the responder), and `Layer/Requests.md` has the full example.

## Options

Each option is a step of the layer's builder. Defaults are those of `RequestsOptions` in `Layer/Requests.h`.

| Option | Default | Meaning |
|---|---|---|
| `Transfers(n)` | 0 | Transfers the layer runs at once, in both directions. 0 links no transfer code. |
| `PartBytes(n)` | 0 | Data bytes of one PART. 0 takes the room of the link's packet below the layer, less the PART header and the width. |
| `MaxTransferBytes(n)` | 16 MiB | Largest transfer. Below 4 GiB. It sets the width of the part number. |
| `TransferWindow(n)` | 256 | Parts a receiver holds or asks at once. A multiple of 8, so the bitmaps are whole bytes. |
| `AskRanges(n)` | 4 | Ranges one ASK asks for, and the sender's queue of asked ranges per transfer. |
| `StallAsks(n)` | 8 | Asks in a row with no new part that end a transfer with `timeout`. Zero is refused. |
| `TransferCrc()` | off | The CRC-32 of the whole data (`Checksum::Crc32IsoHdlc`). Off links no CRC code. |
| `TransferCrcEngine(engine)` | `CrcEngine::bitwise` | The engine of that CRC: `CrcEngine::bitwise`, `CrcEngine::nibble`, `CrcEngine::table` or `CrcEngine::slicing`. Needs `TransferCrc()` before it in the chain, and is refused without it. |

Per command: `.Download()` or `.Upload()`, and the usual `.ReplyTimeoutMs(n)` and `.TicketTimeoutMs(n)`. A download's requester sends with
`Send(body, sink)`, or `Send(body, sink, ResumeAt{...})`, and an upload's requester with `Send(body, source)`.

The `StallAsks` and the deadlines do their work on the wire, so their rules are in the sections below.

## Data objects

Both are interfaces (`Requests/Transfer.h`), with virtual methods. The layer holds a pointer, so a transfer takes any of them at run time.

### ISource

The data a download sends, or an upload sends from the requester.

- `Size()`: the length in bytes.
- `Tag()`: changes whenever the data changes. A resumed transfer compares it.
- `Read(offset, bytes)`: copies the bytes at an offset. `busy` means nothing is sent this time, and the same part is read again at the next
  `Process`. Any other error ends the transfer.
- `Crc32()`: the CRC-32 of the whole data, when the source knows it in advance (a file). The default answers `notSupported`.

### ISink

The place an upload writes to, or a download's requester writes to.

- `Write(offset, bytes)`: stores the bytes at an offset. `busy` drops the part unmarked, and it is asked again, which paces the sender. Any
  other error ends the transfer. The size of a transfer is the peer's claim, so `Write` checks its own bounds and answers `outOfRange` past
  what it can take.
- `ReadBack(offset, bytes)`: copies stored bytes back, for the CRC check. The default answers `notSupported`.
- `Commit()`: called once, when every byte of the transfer is written, and before the transfer is reported complete. The receiver calls it
  once every part is held and the CRC is whole, before it asks with the done flag, so the sender's FINAL (or END) comes after it, and before
  the whole-transfer CRC is compared. `busy` asks again at the next `Process`, and the done flag waits for it. Any other error ends the
  transfer with that error, as a `Write` error does, and `Finish` gets it. The default answers `ok`, so a sink that has nothing to flush
  costs one virtual call per transfer. A sink that stages its writes (`WriteBehindSink`) flushes them here.
- `Finish(result, size, crc)`: called once, with the result, the size and the CRC-32 when it is known.

### MemorySource and MemorySink

- `MemorySource(memory, offset, size, tag)` reads an `IReadableMemory`. A read that leaves the source is `outOfRange`.
- `MemorySink(memory, offset, capacity)` writes an `IRandomAccessMemory`. The part at `o` goes to `offset + o`. A write past `capacity` is
  `outOfRange`, and the memory is not written. It has `ReadBack`, and it keeps the result of `Finish` (`Finished()`, `FinalResult()`,
  `FinalSize()`).

The wiki for `FileSource` and `FileSink` is on the PC pages.

### ReadAheadSource and WriteBehindSink

Two decorators stage the parts of a transfer in a buffer that the caller owns, so the device's storage is read and written in large
blocks. They are described on their own pages: [ReadAheadSource](ReadAheadSource) wraps an `ISource`, and
[WriteBehindSink](WriteBehindSink) wraps an `ISink`.

## Pause, resume, cancel

- **Pause.** The receiver sends no ASK, so the sender gets no new asks. `Handle::Pause(id)` on a download's requester, and `Ticket::Pause()`
  on an upload's responder after `Receive`. Both return `ok`, and a second pause changes nothing.
- **Resume.** `Handle::Resume(id)` and `Ticket::Resume()`. The receiver forgets which parts it asked for, and the first ASK carries the resume
  flag, so the sender drops its queued ranges. `Pause` and `Resume` return `notFound` for an id with no running transfer of this layer.
- **The limit of a pause.** Pause is the receiver not asking, so the sender ends the transfer with `timeout` after its idle limit. A download
  responder's limit is the larger of `TicketTimeoutMs` and two `ReplyTimeoutMs` while it sends; an upload requester's is two
  `ReplyTimeoutMs`. A longer pause needs a resume from the application's record.
- **Cancel.** The request's Cancel. A download's requester cancels the request; the responder ends the transfer with `operationCancelled`.
  The sink gets `operationCancelled` too.

## The data tag and ResumeAt

- **The tag.** The sender compares the ASK's data tag with its source's `Tag()` at each ask. A mismatch ends the transfer with an error
  FINAL of code 7 (`CodeDataChanged`). The result is `invalidData`, and `Final::DataChanged()` is true for that final and for no other. A
  version 1 reader that does not know code 7 sees `invalidData`.
- **Download resume.** `Send(body, sink, ResumeAt{size, dataTag, base})`. `base` is in bytes. The transfer starts at the part that holds it,
  rounded down, so the parts below are not asked, and the first ASK carries the resume flag. A START whose size or data tag differs ends the
  transfer with `invalidData` and `DataChanged()`, after a CANCEL goes out, and no ASK is sent. The sink gets `Finish(invalidData, ...)`.
- **Upload resume.** `Ticket::ReceiveFrom(sink, status, base)`, with the same rounding. `Ticket::Declared()` gives the size, the part size and
  the `dataTag` of the request's START tail, so the handler compares them with its own record before it resumes.
- **A restarted sender** has lost the request, so its asks get no reply, and the receiver ends the old transfer with `timeout` through
  `StallAsks`. The application then starts a new request with `ResumeAt`.
- **Neither form persists the window.** The application keeps the record of what its sink wrote.

## The CRC

`TransferCrc()` makes both ends check the CRC-32 (`Checksum::Crc32IsoHdlc`, IEEE) of the data over bytes `[0, size)`.

- **The sender** knows the CRC in one of two ways:
  - when the source answers `Crc32()`, the value is used, and the START (or the upload tail) carries it;
  - otherwise it reads the parts in order as it sends them, and after the ask that says done it reads the rest in 32-byte chunks. Each
    `Process` reads at most one part's length, and a `busy` source waits.
- **The START** carries the CRC after its fields when the sender knows it at that point: 4 more bytes.
- **A download's FINAL** of code ok carries the CRC at offset 6, right after the status byte. A download's FINAL has no reply body (its reply
  is the data), so the CRC is the only thing after the status. This is the place the design's "after the reply body" names. The user's body
  of a FINAL follows the status and is not part of the CRC.
- **An upload's END** carries the requester's CRC-32 after its code. The upload's START tail carries the CRC after its width and data tag.
- **The receiver:**
  - with a sink whose `ReadBack` answers, the receiver keeps a running CRC; a part written at the cursor is added from its packet, and a part
    written above a hole, or below a resumed base, is read back in 32-byte chunks (at most one part's length per `Process`);
  - with a sink whose `ReadBack` answers `notSupported`, the receiver checks only the START's CRC against the FINAL's or END's, and the
    sender's CRC goes to `Finish` for the application to check.
- **The limit.** A part that arrives in order is added from its packet, so a sink that corrupts that part on its way to storage is not seen.
  Only the parts that are read back are checked against the sink.
- **The cost.** The option adds 4 bytes to each packet that carries a CRC, and the CRC state and the read-back code of each side. The size rows
  are in the section below.
- **The engine.** `TransferCrcEngine(VUB::CrcEngine::table)` computes the CRC with `Checksum::Crc32IsoHdlc::With<Checksum::CrcTable>`. The
  default, `CrcEngine::bitwise`, is `Checksum::Crc32IsoHdlc` as before, so a layer that does not name an engine builds the same code. The
  engines cost, for the CRC-32 (`Checksum/CRC/Crc.md`, Engines):
  - `bitwise`: no table, eight steps of about five instructions per byte on a Cortex-M4;
  - `nibble` (`CrcEngine::nibble`): a 16-entry table of 32 bits, 64 bytes of flash, two lookups per byte;
  - `table` (`CrcEngine::table`): a 256-entry table of 32 bits, 1024 bytes of flash, one lookup per byte;
  - `slicing` (`CrcEngine::slicing`): eight 256-entry tables of 32 bits, 8 KB of flash, eight bytes per step (`Checksum::CrcSlicing`).
  Every engine has RAM of 0 for its table, which is in flash. The size rows of the section below measure the default; the table's cost is
  the flash above.
- **The wire does not change.** Every engine gives the same CRC, so the two ends of a transfer may use different engines: a sender with the
  table engine and a receiver with the bitwise one, or the reverse, complete and check the same CRC-32. The engine is local to each side.

## Results

The result of a transfer is the requester's final handler result (the download requester, or the upload requester), and the sink's `Finish`
result (the receiver's sink, which the transfer's receiver gives once).

| Outcome | Result | Final code on the wire | Sink's `Finish` |
|---|---|---|---|
| Every part held, FINAL ok (download), or END ok (upload) | `ok` | 0 | `ok`, the size, and the CRC when known |
| FINAL ok but parts still missing | ok on the wire; the sink's result is `invalidData` | 0 | `invalidData` |
| CRC mismatch (download FINAL or upload END) | `invalidData` | 3 | `invalidData` |
| Data changed under the transfer, or a resumed START that differs | `invalidData`, with `DataChanged()` | 7 | `invalidData` |
| The application cancels | `operationCancelled` | 1 | `operationCancelled` |
| `StallAsks(k)`: k asks in a row with no new part | `timeout` | 5 | `timeout` |
| The request's deadline (the idle limit, or the guard of the FINAL) | `timeout` | 5 | `timeout` |
| A source read error on a download | `invalidData` | 3 | `invalidData` |
| A source read error on an upload (the requester sends its Cancel) | `invalidData` | Cancel, then the responder ends the ticket | `invalidData` |
| A sink error other than `busy` (a download's sink, say `outOfRange`) | the sink's error | the requester gets the responder's final after its CANCEL | the sink's error |
| A sink error on an upload's responder | `invalidData` | 3 | `invalidData` |
| A sink's `Commit` error other than `busy`, on an upload's responder | `invalidData` | 3 | the commit's error |
| A sink's `Commit` error other than `busy`, on a download's requester | the commit's error | the responder's final after its CANCEL | the commit's error |
| An upload refused by the handler, or by the START checks | the refusal status | the status final, no part sent | the refusal |

The FINAL codes are those of the table of [Requests Wire](../Layer/Requests#wire). A `busy` sink is not a result: the part is dropped and asked
again, and it counts as progress for `StallAsks`.

The rows about the download sink's error and the upload responder's sink error are read from `Receiver.h` (the CANCEL on a download, lines
456 to 466; no CANCEL on an upload) and from `Responder.h` (the error final of a download source failure, line 1696). No test in the suite
gives those two rows literal bytes.

## Wire

Each kind is byte 0 of a packet of the requests layer, and every multi-byte field is little-endian. `number(2)` and `tag(1)` are the open
request's, so no transfer number exists. The part index has `w` bytes, which START carries; `w` is 1 to 4. A part of a closed request is
dropped by its number. Each kind has one direction: START, ASK and PART belong to a download; UPLOAD ASK, UPLOAD PART and END to an upload.

Every table gives the byte offset, the size, and the meaning. The hex example is copied from the named test, which checks those bytes.

### START (0x06), from the responder, sequenced

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | kind `06` |
| 1 | 2 | number |
| 3 | 1 | tag |
| 4 | 4 | size |
| 8 | 2 | partBytes |
| 10 | 1 | width `w` |
| 11 | 4 | dataTag |
| 15 | 4 | crc, only when the source knows it (19 bytes in all; else 15) |

Example, 15 bytes, from `TestVubTransferWire.cpp` line 63, which encodes number `0x0102`, tag 3, size `0x01020304`, partBytes 50, width 3,
dataTag `0x0A0B0C0D`:
`06 02 01 03 04 03 02 01 32 00 03 0D 0C 0B 0A`

With the CRC, 19 bytes, line 90, CRC `0xDEADBEEF`: the same, then `EF BE AD DE`.

### ASK (0x07), from the receiver, and UPLOAD ASK (0x0A), from the upload's receiver

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | kind `07` (`0A` on an upload) |
| 1 | 2 | number |
| 3 | 1 | tag |
| 4 | 1 | flags: `01` done (every part has come), `02` resume (the first ask after a pause or a restart) |
| 5 | 4 | dataTag |
| 9 | 1 | count of ranges |
| 10 | count × (w + 2) | each range: first part (`w` bytes), then length (2 bytes) |

Example, width 3, done and resume, two ranges (`first 0x000100 length 16`, `first 5 length 1`), from `TestVubTransferWire.cpp` line 149
(the upload form is line 329, with kind `0A`):
`07 01 00 07 03 44 33 22 11 02 00 01 00 10 00 05 00 00 01 00`

Example, done only, no ranges, from line 171: `07 01 00 07 01 44 33 22 11 00`

### PART (0x08), from the sender, not acknowledged, bulk lane; UPLOAD PART (0x0B) from the upload's requester

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | kind `08` (`0B` on an upload) |
| 1 | 2 | number |
| 3 | 1 | tag |
| 4 | w | index of the part |
| 4 + w | rest | the bytes of the part |

Example, width 3, index `0x000102`, data `AA BB`, from `TestVubTransferWire.cpp` line 222 (the upload form is line 352, kind `0B`):
`08 01 00 07 02 01 00 AA BB`

### The upload tail (START of an upload request)

The request carries the START's fields after its body. The tail has no number or tag, since the request's are its own.

| Offset in the tail | Size | Field |
|---:|---:|---|
| 0 | 4 | size |
| 4 | 2 | partBytes |
| 6 | 1 | width `w` |
| 7 | 4 | dataTag |
| 11 | 4 | crc, only when the source knows it (15 bytes in all; else 11) |

Example, 11 bytes, size `0x01020304`, partBytes 50, width 3, dataTag `0x0A0B0C0D`, from `TestVubTransferWire.cpp` line 401:
`04 03 02 01 32 00 03 0D 0C 0B 0A`

With the CRC `0xDEADBEEF`, 15 bytes, line 412: the same, then `EF BE AD DE`.

The whole request of such a tail is cut in `TestUploadRequestCarriesTailAfterBody` (line 421 to 437): the user body `AB CD` sits between the
5-byte header and the tail.

### END (0x09), from the upload's requester, sequenced

| Offset | Size | Field |
|---:|---:|---|
| 0 | 1 | kind `09` |
| 1 | 2 | number |
| 3 | 1 | tag |
| 4 | 1 | code (`0` ok, or an error code) |
| 5 | 4 | crc, only when the requester knows the CRC (9 bytes in all; else 5) |

Example without the CRC, from `TestVubTransferWire.cpp` line 278 (number 1, tag 7, code 0): `09 01 00 07 00`

Example with the CRC, code 7 and CRC `0x12345678`, from line 298: `09 01 00 07 07 78 56 34 12`

### FINAL (0x03), from the responder

The common header is `03 number(2) tag(1) code(1)`. A download's FINAL with the code ok carries a status and, with `TransferCrc()`, the CRC.

| Form | Layout | Size |
|---|---|---:|
| error | `03 number tag code` | 5 |
| ok, no CRC | `03 number tag 00 status body` | 6 + body |
| ok, with the CRC (a download) | `03 number tag 00 status crc(4)`, offset 6 to 9 is the CRC | 10 |

The error final of code 7 is `03 number tag 07`. Example, from `TestVubDownload.cpp` line 471, in `TestTagChangeEndsWithDataChanged`
(number 11, tag 7): `03 0B 00 07 07`

The download FINAL with the CRC has no literal bytes in the suite. Its layout (the status at offset 5, the CRC at 6 to 9, and the length of 10)
is checked in `TestVubTransferCrc.cpp`, `TestDownloadFinalCarriesTheCrcInHex` (line 485 onward), by value and not as a literal.

### The error codes of FINAL

| Code | Result | Note |
|---:|---|---|
| 0 | ok | the status and the body follow |
| 1 | `operationCancelled` | a cancel |
| 2 | `notSupported` | an unknown command, or no handler |
| 3 | `invalidData` | a body too short, a bad bool, a source read error, a CRC mismatch |
| 4 | `busy` | no free ticket |
| 5 | `timeout` | the responder's ticket deadline, or a stall |
| 6 | `invalidParameter` | reserved; not sent in this version |
| 7 | `invalidData`, with `DataChanged()` | the data changed |
| 8 to 255 | `invalidData` | not used; a version 1 requester reads them as invalidData |

Statuses `F0` to `FF` are reserved for the layer. A FINAL or an INTERIM with such a status is refused as `invalidData`.

## Size

The transfer rows of the size table (`.test/size/Size.cmake`, measured on Cortex-M4 and Cortex-M0+ with the ARM compiler at `-Os`, nano and
nosys specs; RAM is data plus bss). Each row's cost is its configuration minus its baseline. The rows:

| Row | Role | Options | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---|---|---:|---:|---:|---:|
| (T1) | download responder | one transfer, `MemorySource`, no CRC | 3064 | 508 | 3468 | 508 |
| (T2) | download requester | one transfer, no CRC | 3520 | 196 | 3984 | 196 |
| (T3) | upload responder | sessionless Reliable window 1, `MemorySink`, no CRC | 4188 | 500 | 4376 | 500 |
| (T2 CRC) | download requester | `TransferCrc()` | 4100 | 224 | 4748 | 224 |
| (T4) | download responder | `TransferCrc()` | 3624 | 532 | 4096 | 532 |
| (T5) | upload responder | `TransferCrc()`, sink with `ReadBack` | 4716 | 528 | 5008 | 528 |

- **(T1)** a download responder, one transfer, no CRC.
- **(T2)** a download requester, one transfer, no CRC.
- **(T3)** an upload responder: sessionless Reliable with window 1, a `MemorySink`, no CRC.
- **(T4)** T1 with `TransferCrc()`.
- **(T5)** T3 with `TransferCrc()`, and the sink answers `ReadBack`, so the receiver reads back the parts it did not add in order.
- **(T2 CRC)** T2 with `TransferCrc()`.

Each row's baseline is the same chain with no requests layer.
