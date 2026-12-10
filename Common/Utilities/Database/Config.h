#pragma once
#include <Utilities/Database/Storage/SegmentTypes.h>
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
	// Longest value kept inline in a leaf. A longer value fails with invalidArgument until overflow pages exist.
	uint32 maximumInlineValueBytes = 128U;
};


}  // namespace EBDB
