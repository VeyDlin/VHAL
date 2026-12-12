#pragma once
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>


namespace EBDB {


// Identifies a tree. Ids are never reused.
using TreeId = uint32;


// Kind of a tree, stored as one byte in its catalog entry.
enum class TreeKind : uint8 {
	ordered = 1,
};


// Sizes of a database. The engine uses no memory beyond the arena that Database::RequiredArenaBytes reports for these values, and no
// allocation happens after open.
struct Config {
	// Geometry of the segment store: page size and segment size, fixed at creation.
	SegmentStoreConfig segmentStore {};
	// Page cache frames. A frame holds one tree page: a committed page (clean, evicted least recently used) or a page of the open batch
	// (dirty, kept until the batch commits or aborts).
	uint32 frameCount = 32U;
	// Longest key in bytes. Keys compare byte by byte.
	uint32 maximumKeyBytes = 64U;
	// Longest value kept inline in a leaf. A longer value is stored in a chain of overflow pages.
	uint32 maximumInlineValueBytes = 128U;
	// Longest value of any kind, inline or in overflow pages.
	uint32 maximumValueBytes = 4096U;
	// Overflow pages one batch may write. A value needs one page per chunk of its bytes, so this bounds the batch's large values.
	uint32 maximumOverflowPagesPerBatch = 8U;
	// Segment files the store keeps at once, the open one included. The segment usage table holds one entry for each.
	uint32 maximumSegments = 32U;
	// Segments kept free for cleaning, at least 2. A user commit that adds live pages must leave this many free, after the segments it
	// retires are counted. A user commit that adds none (a delete, an update in place) may use all but the last of them, and cleaning
	// commits may use all of them.
	uint32 reservedSegments = 2U;
	// Cleaning runs in a commit when fewer segments than this are free.
	uint32 cleanThreshold = 4U;
	// Live pages a commit relocates out of its victim segment outside pressure. Under pressure the victim is relocated whole, as far as the
	// batch has room.
	uint32 cleanPagesPerCommit = 4U;
	// Snapshots open at once. A snapshot keeps the segments it reaches, so this bounds how much a reader can hold back.
	uint32 maximumSnapshots = 8U;
};


}  // namespace EBDB
