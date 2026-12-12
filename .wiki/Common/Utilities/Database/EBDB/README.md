# Database

An embedded database for VHAL: ordered trees of byte keys and values, stored in one arena and in a few files on any file system that
implements `IFileSystem`. It is header-only, in the namespace `EBDB`, and it never allocates: every buffer is an arena or a span the
caller gives. Every failure is a `ResultStatus`.

The on-disk format is described in [Format.md](Format.md). The source is in `Common/Utilities/Database/EBDB/`, and the tests are in its
`.test` folder under the label `EBDB`.

> Status: host-tested only. The headers compile with `-Wall -Wextra -Werror -Wconversion` and run under the test runner. No target build
> or device port exists yet.

---

## Table of Contents

- [Quick Start](#quick-start)
- [Configuration](#configuration)
- [Arena and Sizes](#arena-and-sizes)
- [Batches](#batches)
- [Reads, Snapshots and Cursors](#reads-snapshots-and-cursors)
- [File System Contract](#file-system-contract)
- [Durability](#durability)
- [Errors](#errors)
- [Limits](#limits)
- [Tests](#tests)

---

## Quick Start

```cpp
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>

using EBDB::Config;
using EBDB::Database;
using EBDB::TreeKind;

ResultStatus Store(IFileSystem& fileSystem, std::span<uint8> arena) {
	Config config;
	config.maximumKeyBytes = 16U;
	config.maximumInlineValueBytes = 80U;

	Result<Database> database = Database::Create(fileSystem, "DB", config, 0x1234U, arena);
	if (!database.IsOk()) {
		return database.Error();
	}
	if (database->Begin() != ResultStatus::ok) {
		return ResultStatus::tooManyTransactions;
	}
	Result<EBDB::TreeId> orders = database->CreateTree("orders", TreeKind::ordered);
	if (!orders.IsOk()) {
		return orders.Error();
	}
	const std::array<uint8, 2> key = {'o', '1'};
	const std::array<uint8, 4> value = {'p', 'a', 'i', 'd'};
	const ResultStatus inserted = database->Insert(*orders, key, value);
	if (inserted != ResultStatus::ok) {
		return inserted;
	}
	Result<EBDB::CommitReceipt> committed = database->Commit();
	return committed.IsOk() ? ResultStatus::ok : committed.Error();
}
```

`Create` writes an empty database into the directory. `Open` recovers the last commit from the same directory and needs the same
configuration. Both take the arena that the database lives in.

---

## Configuration

`EBDB::Config` (in `Config.h`):

| Field | Default | Meaning |
|---|---|---|
| `segmentStore.pageSize` | 1024 | Page size in bytes, a power of two from 512 to 8192. Fixed at creation. |
| `segmentStore.segmentSize` | 65536 | Segment file size, a multiple of the page size with room for at least two pages. |
| `frameCount` | 32 | Page cache frames, at least 16. Dirty frames of one batch must fit. |
| `maximumKeyBytes` | 64 | Longest key, at least 4. |
| `maximumInlineValueBytes` | 128 | Longest value, at least 78. |

`LayoutFor` checks the whole configuration. A geometry that cannot hold the largest batch the frame count allows is refused with
`invalidArgument`. So is a `maximumValueBytes` whose overflow chain needs more pages than `maximumOverflowPagesPerBatch`: such a
configuration has no arena, and `Create` fails.

`Commit` returns a `CommitReceipt`. Its `retirementFailed` field is set when the commit is durable but the file system refused the removal
of a segment it retired. The database stays usable, and the next `Open` removes the file. Format.md, "Retirement and Admission", has the
details.

---

## Arena and Sizes

`Database::RequiredArenaBytes(config)` gives the arena size. It returns 0 when the configuration is not valid. The arena must be aligned
for the database's objects, and it must stay alive for as long as the database, its snapshots and its cursors are used.

Measured on the host with the default configuration (1024-byte pages, 32 frames, 64-byte keys, 128-byte values): **38544 bytes**.
With the test geometry (512-byte pages, 16-byte keys, 80-byte values, 32 frames): **20432 bytes**.

Sizes of the handles: `Database` 8 bytes, `Snapshot` 24 bytes, `Cursor` 72 bytes. A cursor needs a workspace of
`Database::CursorWorkspaceBytes()` bytes, which is twice the key limit, and that workspace must outlive the cursor.

---

## Batches

Writes happen in one batch at a time.

| Call | Result |
|---|---|
| `Begin()` | Opens a batch. `tooManyTransactions` if one is open. |
| `CreateTree(name, kind)` | A tree id. `nameNotUnique` when the name exists. |
| `Insert(tree, key, value)` | `duplicateKey` when the key exists. |
| `Update(tree, key, value)` | Sets the value, adding the row when the key is absent. |
| `Delete(tree, key)` | `Result<bool>`: whether the row existed. |
| `Commit()` | Publishes every change of the batch in one commit record. `transactionTooLarge` when the batch cannot fit one segment; the batch then stays open and the caller aborts it. |
| `Abort()` | Discards the batch. |

Reads inside a batch see the batch's own changes. Writes outside a batch fail with `invalidArgument`. A batch that cannot hold its dirty
pages in the cache fails the write with `outOfMemory`, before anything changes, so the caller can still abort it cleanly.

---

## Reads, Snapshots and Cursors

- `Find(tree, key, valueOut)` returns the value length, or `notFound`.
- `FindTree(name)` returns the tree id.
- `OpenSnapshot()` gives a `Snapshot` of the last commit. A snapshot keeps reading the same rows after later commits, because a commit
  never rewrites a page an earlier commit wrote. At most `Config::maximumSnapshots` (8 by default) snapshots are open at once; the next
  `OpenSnapshot()` fails with `tooManyTransactions`. An open snapshot holds back the segments it reaches (see Format.md).
- `OpenCursor(tree, startKey, endKey, workspace)` walks rows forward from `startKey` up to `endKey` (exclusive). `Next(keyOut, valueOut)`
  returns the next row's lengths, or nothing at the end. The cursor keeps its position as a key, so the tree may change between calls.

---

## File System Contract

The store needs these operations of `IFileSystem`: `Open` (read, write, create, truncate), `Read` and `Write` at the current position,
`Seek` to the start or the end, `Sync`, `Close`, `Stat` (for the size) and `Remove`. The database writes files by appending, and it reads
them front to back, so no random write is needed.

Paths are plain names in one directory: `ANCHOR0.EBD`, `ANCHOR1.EBD` and `Sxxxxxxx.EBD`. A path is valid only for the call it is passed to,
so the database copies the directory name.

How the store reads the file system's `ResultStatus`:

| File system result | Database result |
|---|---|
| `noSuchFileOrDirectory` from `Stat` or `Open` of an anchor | the file is absent; `PathExists` reports `false` |
| no anchor exists on `Open` | `noSuchFileOrDirectory` |
| a write that stops early | `ioError` (never retried) |
| any other failure | passed through unchanged |

---

## Durability

- Data written and then synced is durable. Data written but not synced may, after a power cut, be missing, cut short or replaced by
  garbage. The database's checks (page checksums, the record chain, the segment header identity) reject all of these.
- A commit is durable when `Commit()` returns `ok`. Before that, its pages may or may not survive, and the batch is not visible after a
  restart.
- Any failed commit poisons the store: later commits fail with `ioError` until the database is opened again. Commit numbers are never
  reused, so a torn commit cannot collide with a later one.
- Recovery scans the segments from the newest checkpoint, adopts the records that verify and continue the chain, and opens a fresh
  segment for new commits. Nothing is truncated.

The crash sweep in `.test/TestBTreeCrashHarness.cpp` cuts power at every I/O step of two workloads, and checks each recovery as above.

---

## Errors

| Result | Meaning |
|---|---|
| `invalidArgument` | Bad configuration, key or value or name length, a write outside a batch, a commit record passed as a page, a misaligned arena. |
| `outOfMemory` | The arena is too small, or the cache cannot hold the batch's dirty pages. |
| `transactionTooLarge` | A commit does not fit in one segment. |
| `ioError` | A short write, a store poisoned by a failed commit, or a database that is closed or unusable. Other file-system failures are passed through as the file system reports them. |
| `dataCorrupted` | A page, a node, a record, an anchor or a segment header fails its checks. |
| `notFound` | A key or a tree is absent. |
| `nameNotUnique` | A tree name exists. |
| `duplicateKey` | Insert of a key that exists. |
| `tooManyTransactions` | `Begin` while a batch is open. |
| `fileExists` | `Create` over an existing store. |
| `noSuchFileOrDirectory` | `Open` of a directory that holds no store. |
| `filled` | The store has no room for the commit: a commit that grows the live pages would leave fewer than `reservedSegments` free, a commit that does not grow would take the segment table past `maximumSegments - reservedSegments + 1`, or any commit would pass `maximumSegments`. Nothing is written; a delete or an update in place may still succeed while the table is below that limit. |
| `notSupported` | A segment or anchor of another format version. |

---

## Limits

- Keys: 0 to `maximumKeyBytes` bytes. Values: 0 to `maximumValueBytes` bytes. A value longer than `maximumInlineValueBytes` is kept in
  overflow pages, at most `maximumOverflowPagesPerBatch` of them per batch.
- Segments: `maximumSegments` segment files at most, the open one included (default 32). `reservedSegments` (default 2, at least 2; a smaller
  value is refused at `Create` and `Open`) are kept for cleaning: a user commit that grows the live pages leaves them free, and a user
  commit that does not grow may use the first of them, and the rest stay for cleaning. Cleaning commits may use every segment. `cleanThreshold` (default 4) starts
  cleaning outside pressure. Under pressure, `Begin()` runs cleaning commits before it opens the batch, until the victim retires or
  cleaning cannot continue. A segment that an open snapshot keeps is never chosen as a victim. Segments that hold no live page are deleted once no
  snapshot reaches them.
- Tree names: 1 to 64 bytes.
- Segment sequences: up to 36^7 - 1 (78364164095).
- Tree depth: at most 16 levels, so a search visits at most 17 nodes.
- Keys compare as unsigned bytes, lexicographically, shorter first.
- Writable bound: with the defaults a growing commit is refused once 30 of the 32 segments hold data, about 30 × 63 = 1890 live pages.
  Below that, deletes and updates keep working while cleaning moves live pages out of the emptiest segments. Format.md, "Retirement and
  Admission", gives the rules.

---

## Tests

The tests are in `Common/Utilities/Database/EBDB/.test/` and run as the label `EBDB`. Each `Test*.cpp` file is one executable with its own
`main`, and runs its checks in a fixed order.

| File | Checks | Time (gate build) |
|---|---|---|
| `TestCrc32c.cpp` | CRC-32C check value, continuation, bit flips, the table engine against the bitwise one | 0.20 s |
| `TestFileNames.cpp` | Segment and anchor names, base-36 digits, parsing | 0.15 s |
| `TestSegmentStore.cpp` | Commits across reopen, arena sizes, anchors and fallback, the commit chain, page checksums, refusals | 0.14 s |
| `TestBTree.cpp` | Named trees, rows, splits, range scans, drain, snapshots, frame shortage, refused arguments, batches, a store filled to `filled` and cleaned under deletes and updates, overflow values through replacement, cleaning and reopen | 1.73 s |
| `TestBTreeModel.cpp` | Random batches over two trees against an ordered map, six seeds; one value in four is an overflow value | 0.41 s |
| `TestBTreeCorruption.cpp` | Ten damaged-store cases (usage table and overflow chain included), each checked against a repaired-control test | 1.17 s |
| `TestCrashHarness.cpp` | Segment store power-cut sweep, 12 seeds | 24.77 s |
| `TestBTreeCrashHarness.cpp` | Database power-cut sweep, 4 seeds, one value in four overflow-sized | 7.09 s |

The support headers are `DatabaseTest.h` (runner and checks), `DatabaseSupport.h` (geometry, random source, full tree read) and
`FaultInjectingFileSystem.h` (an `IFileSystem` in RAM with power-cut injection).
