# Database On-Disk Format

Format version 1. The format has two layers: the segment store (files of page slots, commit records and two anchors), and the
database on top of it (B+tree trees, a catalog tree and atomic write batches). Both layers use the same pages and commit records, so
one commit publishes a whole batch.

Every multi-byte integer is little-endian, except catalog keys, which are big-endian so that rows sort by tree id. Offsets are in bytes
from the start of the structure they belong to. Every checksum is CRC-32C (Castagnoli, reflected polynomial 0x82F63B78, initial value
and final xor 0xFFFFFFFF), computed over the whole block with the checksum field counted as four zero bytes. It is `Checksum::Crc32C`
in VHAL.

---

## Files

All files of one store live in one directory. Names are 8.3, upper case.

| Name | Content |
|---|---|
| `ANCHOR0.EBD`, `ANCHOR1.EBD` | Two anchors. Anchor sequence `n` is written to `ANCHOR(n mod 2).EBD`. |
| `Sxxxxxxx.EBD` | Segment with sequence `n`, written as seven base-36 digits (0-9, then A-Z). |

`Create` writes segment 0, then anchor sequence 1 (to `ANCHOR1.EBD`). It refuses to run when an anchor file exists (`fileExists`).

## Geometry

- Page size: a power of two, from 512 to 8192 bytes. Fixed at creation.
- Segment size: a multiple of the page size, at least two pages.
- Slot `i` of a segment is at file offset `(i + 1) * pageSize`. The segment header occupies the first page-sized region. A segment has
  `segmentSize / pageSize - 1` slots.
- A page address is `(segment sequence, slot)`.

## Segment Header (36 bytes, at offset 0)

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `EBDS` |
| 4 | 2 | format version (1) |
| 6 | 2 | reserved, zero |
| 8 | 4 | page size |
| 12 | 4 | segment size |
| 16 | 8 | segment sequence |
| 24 | 8 | store identity |
| 32 | 4 | checksum over bytes 0..31 |

The bytes from 36 to the end of the first page-sized region are zero. The header is written and synced before the segment takes any
commit.

## Page (pageSize bytes, one slot)

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | page type: 1 = data (2 = commit record, see below) |
| 1 | 1 | tree level: 0 for leaves, one more per level up (0 for the catalog's data pages too) |
| 2 | 2 | reserved, zero |
| 4 | 4 | object id: 0 for the catalog tree, the tree id for every other tree |
| 8 | 8 | commit sequence that wrote the page |
| 16 | 8 | segment sequence the page was written to (checked against the file on every read) |
| 24 | 16 | cleaner key: opaque, zero until cleaning exists |
| 40 | 4 | payload length |
| 44 | 4 | checksum over the whole page (pageSize bytes) |
| 48 | pageSize - 48 | payload, followed by zeros |

Payload capacity is `pageSize - 48`: 464 bytes at 512, 976 at 1024.

## Commit Record (in whole slots, directly after the commit's pages)

A commit with `n` pages and a root payload of `r` bytes writes its `n` page slots, then one record of `recordLength = 48 + 4n + r`
bytes, padded with zeros to a whole number of slots. The record occupies `ceil(recordLength / pageSize)` slots.

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | record type: 2 (commit record) |
| 1 | 3 | reserved, zero |
| 4 | 4 | record length in bytes |
| 8 | 8 | commit sequence |
| 16 | 8 | segment sequence (the segment holding the record) |
| 24 | 4 | checksum of the previous commit record (the genesis checksum for commit 1) |
| 28 | 4 | page count `n` |
| 32 | 4 | root payload length `r` (at most 64) |
| 36 | 4 | reserved, zero |
| 40 | 4 | checksum over bytes 0..recordLength-1 |
| 44 | 4 | reserved, zero |
| 48 | 4n | checksum of each page the commit publishes, in page order (each page's checksum field) |
| 48 + 4n | r | root payload |

The record's own checksum is the value that the next record stores in its `previous checksum` field.

The genesis checksum is the CRC-32C of the store identity as 8 little-endian bytes. The identity is chosen by the caller at `Create`,
is written into every segment header and anchor, and seeds the chain. Two stores that share a file system therefore cannot adopt each
other's records.

## Anchor (132 bytes, in an anchor file)

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `EBDA` |
| 4 | 2 | format version (1) |
| 6 | 2 | reserved, zero |
| 8 | 8 | anchor sequence |
| 16 | 8 | store identity |
| 24 | 8 | start segment: recovery scans from this segment |
| 32 | 8 | oldest segment file that may still exist: no segment file below it is left, so the sweep at open starts there |
| 40 | 8 | last commit sequence at the checkpoint |
| 48 | 4 | last commit record checksum at the checkpoint |
| 52 | 4 | page size |
| 56 | 4 | segment size |
| 60 | 4 | root payload length |
| 64 | 64 | root payload of the last commit (zero-padded) |
| 128 | 4 | checksum over bytes 0..127 |

`Checkpoint` writes the anchor with `start segment` = the segment being written, after syncing it. The anchor file is opened for
writing with truncation, written, and synced. The other anchor is untouched until then, so one anchor is always intact.

## Recovery

1. Read both anchors. An anchor is valid when its magic, version and checksum match. Take the valid one with the higher anchor
   sequence. If neither is valid, the store is `dataCorrupted`. An anchor of another format version is `notSupported`. A page size or
   segment size that differs from the caller's configuration is `invalidArgument`. When the newer anchor is damaged, the older one is
   used only if its start segment file exists; otherwise the store is `dataCorrupted`.
2. Scan segment files from the anchor's start segment, in sequence order, until the first file that does not exist. Per segment:
   - the segment header must be valid and match the page size, segment size, sequence and identity, or the segment is skipped;
   - slots are read in order. A data page is skipped when its checksum and segment sequence are valid. A commit record is checked: its
     checksum, its segment sequence, its page count against the slot index, and the checksum of each of its `n` pages (the pages are
     the `n` slots directly before the record). A record that verifies and continues the chain is adopted: its commit sequence is the
     previous one plus 1, and its previous checksum is the previous record's checksum. A valid record that does not continue the chain
     is skipped;
   - the first slot that is neither a valid data page nor a valid record ends the segment's scan. That slot and everything after it in
     the segment is a torn tail.
3. The last adopted record gives the commit sequence, the record checksum and the root payload.
4. Open the segment the store writes into next, the first sequence after the last file scanned. Nothing is truncated; the torn tail stays
   where it is, below the new start.
5. Write a checkpoint at that segment, so the next recovery starts after the torn tail and never scans it again.
6. Sweep the database: remove each segment file below the anchor's start that the usage table does not list. A removal the file system
   refuses stops the open with its status; the sweep is repeated at the next open.

## Commit

1. Check the request: root payload at most 64 bytes, page payloads within capacity, no commit-record pages.
2. If the pages plus the record slots do not fit the rest of the current segment, sync and close it and start the next segment
   (`transactionTooLarge` if the commit does not fit an empty segment).
3. Append each page slot. Append the record, its padding, then sync.
4. Any failure poisons the store: later commits return `ioError` until it is reopened. Commit sequence numbers are never reused, so a
   torn commit cannot later collide with a new one.

## Tree Node (one page)

A node is the payload of one page of the tree. Page level says how far it is from the leaves; the object id says which tree it belongs
to.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | entry count |
| 2 | 2 | used bytes, including this header |
| 4 | ... | entries, in key order, packed |

Each entry is `keyLength` (2 bytes), `valueLength` (2 bytes), the key bytes, then the value bytes.

- A leaf (level 0) holds rows: the value is the row's value.
- An internal node holds children: the value is a reference (below). Its first entry has an empty key, which sorts below every key and
  stands for the leftmost child. Each other entry's key is the first key of its child, so a search takes the last entry whose key is at
  most the search key.
- A node's used bytes never exceed the page's payload capacity (`pageSize - 48`).
- `LayoutFor` refuses a geometry where two of the largest entries (`4 + maximumKeyBytes + max(maximumInlineValueBytes, 12)`) do not fit
  one node. Every split and every merge then has a cut that leaves both halves valid.
- `LayoutFor` also refuses a `maximumValueBytes` whose overflow chain needs more pages than `maximumOverflowPagesPerBatch`, because one
  batch writes the whole chain. A configuration like that has no arena, and `Create` fails.

### Checks on Read

A committed node is checked the first time it is read from the store, before any of its fields is used. A node that fails any check is
`dataCorrupted`, and so is the operation that read it. The checks are:

- the page is a data page of the tree's object id;
- the used bytes are at least the node header and at most the page's payload length;
- walking the entries (count, then lengths) ends exactly at the used bytes, with every key within the key limit and every value within
  the inline limit;
- an internal node has at least one entry, and every entry's value is one reference that is not pending;
- in the catalog, every row has a four-byte key and a value that decodes to a committed root.

Levels are checked on the way down: a child's level must be its parent's level less one, and the root's level is at most 16. A search
therefore visits at most 17 nodes. A pending reference is valid only in a dirty frame of the batch that made it, and is refused in a
committed node.

## Reference (12 bytes)

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | segment sequence of the page |
| 8 | 4 | slot of the page |

A reference is written into a committed page only with a real address. While a batch is open, a reference to a page the batch has
changed but not yet committed is "pending": segment sequence `UINT64_MAX`, and the slot holds the index of the dirty frame. Pending
references never reach the disk. Before the batch commits, each one is replaced with the address the page will be written to.

## Catalog

The catalog is a tree with object id 0. Its rows describe the other trees.

- Key: the tree id, 4 bytes, big-endian, so that rows sort by id.
- Value: `kind` (1 byte, `TreeKind`, `ordered` = 1), `nameLength` (1 byte, 1 to 64), the name bytes, then the root reference of the tree
  (12 bytes).

Ids are never reused. The next id to hand out is kept in the root payload.

## Root Payload (32 bytes)

The commit record carries this root payload, so each commit publishes the catalog and the trees together.

| Offset | Size | Field |
|---|---|---|
| 0 | 12 | root reference of the catalog tree |
| 12 | 12 | root reference of the segment usage page (see Segment Usage) |
| 24 | 4 | next tree id (little-endian) |
| 28 | 4 | reserved, zero |

## Batch Commit

1. Every page the batch changed is a dirty frame. Its address is predicted once from the store's first free slot, and each dirty frame
   gets the address of its position in the batch. The catalog's and the trees' pending references are rewritten to those addresses
   before any page is written.
2. The pages and the root payload go to the store in one commit, so one commit record publishes the whole batch. A batch that fails
   before its commit leaves the old root in place; nothing else refers to its pages.
3. Pages are copy-on-write: a commit never rewrites a page that an earlier commit wrote. An old root therefore still reads its own rows
   after later commits, which is what a snapshot relies on.

## Page Cache and Admission

- Frames hold page payloads. The frame count is at least 16. Clean, unpinned frames are evicted in least-recently-used order. Dirty
  frames are never evicted before their batch commits.
- A mutation first checks that the frames it may need fit: at most `2(T + C) + 2` dirty frames and `max(T, C) + 1` pinned frames, where
  `T` and `C` are the tree and catalog level counts. If they do not fit, it fails with `outOfMemory` before it changes anything, so the
  batch can still be aborted cleanly.
- The record that commits a batch must fit in one segment together with all of its dirty pages. `LayoutFor` checks this for the largest
  batch the frame count allows: `slots >= frames + recordSlots`.

## Limits and Errors

- Keys: from 0 bytes up to `maximumKeyBytes`. Longer keys fail with `invalidArgument`. `maximumKeyBytes` itself must be at least 4, the
  size of a catalog key.
- Values: at most `maximumValueBytes`. A value longer than `maximumInlineValueBytes` is stored in overflow pages (see Overflow Pages). The
  inline limit must be at least 78 so that a catalog entry with a 64-byte name fits. Longer values fail with `invalidArgument`. A batch
  may write at most `maximumOverflowPagesPerBatch` overflow pages.
- Snapshots: at most `maximumSnapshots` are open at once, 8 by default. Opening another fails with `tooManyTransactions`.
- Names: 1 to 64 bytes. Other lengths fail with `invalidArgument`. A name that exists fails with `nameNotUnique`.
- Two rows with one key fail with `duplicateKey`. A batch that is already open fails `Begin` with `tooManyTransactions`.

## Overflow Pages

A value longer than `maximumInlineValueBytes` is written as a chain of overflow pages, and the leaf row keeps a descriptor: the reference of
the first page (12 bytes) and the total length (4 bytes, little-endian).

Overflow page payload:

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | length of the owner key |
| 2 | `n` | owner key (`n` = that length) |
| 2 + `n` | 12 | next reference; the pending marker on the last page |
| 14 + `n` | 4 | chunk length |
| 18 + `n` | chunk length | chunk bytes |

The owner key lets the cleaner check whether a page is still named by its row. A read refuses a chunk whose length is zero, larger than the
rest of the value, or not equal to the payload size of the page, with `dataCorrupted`.

## Segment Usage

Each commit writes a usage page, which the root payload names (offset 12). It lists every segment the store still keeps, oldest first:

- payload: a 4-byte entry count, then 20-byte entries: segment sequence (8 bytes), live pages after the commit (4 bytes), and the commit
  sequence that emptied the segment (8 bytes, zero while the segment has live pages).
- sequences strictly increase; gaps are normal, because retirement removes segments that hold no live page.
- every live count is at most the segment's slot count. A segment with live pages has zero in its emptied-at field. An empty segment was
  emptied by a commit that is not later than the last commit.

The usage page is decoded at open, so a damaged table fails the open with `dataCorrupted`.

## Retirement and Admission

- A segment is retired after a durable commit when all of these hold: its live count is zero in the committed table; it lies before the
  newest valid anchor's start segment; it is not the segment the store writes into; and no open snapshot reaches it.
- A snapshot reaches a segment that was at or before its segment when it opened, when the segment still holds live pages or was emptied
  by a commit after the snapshot opened.
- A checkpoint writes an anchor whose start segment is the current one. It runs after a commit that empties a segment, or leaves fewer than
  `reservedSegments` free, so that retirement can proceed. The anchor also records the oldest segment file that may still exist: the first
  table entry, or the open segment when the table is empty.
- A removal the file system refuses does not fail the commit. The commit is durable, and its receipt has `retirementFailed` set. The
  store stays usable. The oldest-file bound then stops advancing, so the refused file stays above the anchor's bound until the open sweeps
  it. A later commit that retires without a refusal does not move the bound either, while any refused file is outstanding.
- Cleaning moves live pages out of a victim segment, the one that costs least. Outside pressure the victim has the best cost-benefit score
  (`ChooseVictim`) and a commit relocates up to `cleanPagesPerCommit` pages (`CleanBeforeCommit`). Under pressure, when at most
  `reservedSegments + 1` segments are free (`UnderPressure`), the victim is the segment with the fewest live pages (`ChooseFewestLive`),
  and the commit relocates as many of its pages as the batch has room for. Both choices skip the current segment, the segments with no
  live page, and every segment an open snapshot keeps (`SnapshotKeepsSegment`). A relocation that finds no room stops the pass; the cleaner
  keeps its place for the next commit.
- Cleaning before a batch: `Begin()` calls `CleanBeforeBatch` before it opens the batch. While the store is under pressure, each step is
  a cleaning commit (`CommitKind::cleaning`) that carries only relocations, with no user change. Such a commit may use every segment of
  the table, up to `maximumSegments`. The steps repeat until the victim retires, and the loop stops when any of these holds: the store is
  no longer under pressure; no victim can be chosen; an open snapshot keeps the victim's segment, which only a victim chosen before the
  snapshot opened can be; a commit moves no page; the victim finishes but its segment is still in the table; or `maximumSegments`
  commits have run in this `Begin()`. A cleaning commit that
  admission refuses with `filled` writes nothing: the loop ends, and `Begin()` still opens the batch. Any other failure of a cleaning
  commit is returned by `Begin()` and poisons the store, as a failure of any commit does.
- Snapshot-kept victim: before any page of a victim moves, `CleanBeforeBatch` and `CleanBeforeCommit` both call `SnapshotKeepsVictim`. If
  an open snapshot keeps the victim's segment (`SnapshotKeepsSegment`: the snapshot was opened in that segment or a later one), the
  victim is given up, and the cleaner relocates none of its pages. Copies of such a segment could not retire while the snapshot is open.
  The victim choices never pick such a segment, so this check only applies to a victim carried over from an earlier commit, one chosen
  before the snapshot opened.
- Admission (`CommitBatchPass`), counted after the segments the commit retires are dropped:
  - A user commit that grows the live pages must leave `reservedSegments` free, that is, the table holds at most
    `maximumSegments - reservedSegments` entries. Otherwise it fails with `filled` before anything is written.
  - A user commit that does not grow (a delete, or an update in place) may take the table to at most
    `maximumSegments - reservedSegments + 1` entries. Its first reserved segment is for it; the other `reservedSegments - 1` segments are
    for cleaning commits only.
  - A cleaning commit has no reserve check. Any commit whose table would pass `maximumSegments` fails with `filled`.
- `reservedSegments` must be at least 2. `LayoutFor` refuses a smaller value, and a value with `reservedSegments + 2` above
  `maximumSegments`, at `Create` and at `Open`, with `invalidArgument`.
- Bound: with the defaults (`maximumSegments` 32, `reservedSegments` 2, 63 pages per 64 KiB segment), growing commits stop once 30 segments
  hold data, so the store stays writable while its live pages fit in about 30 × 63 = 1890 pages. Below that, cleaning keeps up with
  deletes and updates. The test geometry (8 segments, 2 reserved) passes a fill to `filled`, a delete of 70% of the rows, 500 updates and
  new inserts, with every delete and update returning `ok`.

## Cursor

A cursor walks rows in key order, forward only. It starts at the first row whose key is at or above the start key and stops before the
end key when one is given. A snapshot reads the rows of the last commit as it was when the snapshot was opened, even after later commits.

## Format Decisions

- Node entries carry 16-bit lengths, so a key or value of 64 KiB or more cannot be stored. The configured limits are far below that.
- Internal separators are the first key of the right child, and the first entry of an internal node is an empty key. Searches therefore
  need no special case for the leftmost child.
- Splits cut each node at a balanced point. A node that falls below half its capacity is merged with a sibling or redistributed; the
  root collapses when it has one child left.
- The catalog reuses the tree node format and the same code path, so it survives reopen without a special reader.
- Catalog and tree roots are stored in the commit record's root payload, not in a separate file, so one commit moves everything together.
- Keys and values are opaque bytes. The tree compares keys as unsigned bytes, lexicographically, shorter first.
- Copy-on-write is kept: a commit never rewrites a page, and a segment is deleted only when it is retired (see Retirement and Admission),
  so old roots stay readable for as long as a snapshot reaches them.
- Sequence numbers are 64-bit in headers. Segment names only use the seven base-36 digits, which caps the segment sequence at 36^7 - 1.
- The record is a sequence of whole slots after its pages, not folded into the last page. It is found by the same slot scan as pages,
  which keeps the scan to one kind of step.
- The record lists one checksum per page instead of carrying the pages' contents. Pages are verified by re-reading their slots before
  the record is adopted.
- The anchor carries the last commit's root payload, so `Open` gets a root without reading a record.
- The store identity and the genesis checksum are a format addition. A leftover segment or anchor from another store has a different
  identity, so it is rejected even when its sequence number and checksums are valid.
- Reserved and cleaner-key fields are written as zero; the reader ignores them.
