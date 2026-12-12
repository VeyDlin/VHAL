#pragma once
#include <Utilities/Database/EBDB/BTree/Node.h>
#include <Utilities/Database/EBDB/BTree/Overflow.h>
#include <Utilities/Database/EBDB/BTree/PageCache.h>
#include <Utilities/Database/EBDB/BTree/ReleaseLedger.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/Storage/SegmentStore.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/Database/EBDB/Storage/SegmentUsage.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


namespace EBDB {


// A snapshot open now. It reads the commit it was opened at, and the segment that commit was written into. The snapshot reaches a segment
// that is not newer than that segment and that was emptied after that commit, or still holds pages. Segments born later are never reached.
struct SnapshotMark {
	uint64 commitSequence = 0;
	uint64 segmentSequence = 0;
	bool open = false;
};


// The state of one open database. It is placed in the arena at open; Database refers to it by pointer. The fields of the catalog and the
// batch are described where they are used in DatabaseOperations.h, and the usage table and the cleaner in DatabaseCommit.h.
struct DatabaseCore {
	Config config {};
	SegmentStore store;
	BTree::PageCache cache;
	// The overflow pages of the open batch, and the releases the batch counts per segment.
	BTree::OverflowBatch overflows;
	BTree::ReleaseLedger ledger;
	// One node image, for the tree code. Twice a frame payload plus a key, see BTree::TreeContext.
	std::span<uint8> staging {};
	// One key, for the separator of a split and for the catalog scan.
	std::span<uint8> separator {};
	// Value read from the catalog or from a leaf, sized to the longest inline value.
	std::span<uint8> lookupValue {};
	// Name of the catalog entry last decoded. Kept apart from lookupValue, which later reads overwrite while the entry is still in use.
	std::span<uint8> nameBuffer {};
	// Catalog value being written, sized to the longest inline value.
	std::span<uint8> entryValue {};
	// Page inputs of a commit: one per frame, one per overflow page, and the usage page.
	std::span<PageInput> pageInputs {};
	// Overflow entries allocated for one value, in chain order.
	std::span<BTree::OverflowIndex> chainIndexes {};
	// Segment usage table: the committed entries, oldest first, and the entries the commit being written publishes.
	std::span<Storage::UsageEntry> usageEntries {};
	std::span<Storage::UsageEntry> usageNext {};
	std::size_t usageCount = 0;
	// No segment file below this one is left: the anchor records it, and recovery sweeps from it. It is advanced only while no removal has
	// failed, since a file whose removal failed stays until the next open, below any later segment.
	uint64 oldestFile = 0;
	bool removalFailed = false;
	// Usage page the last commit published, and the buffer its payload is encoded in. The flag is false until the first commit.
	PageAddress committedUsageRoot {};
	bool hasCommittedUsage = false;
	std::span<uint8> usagePayload {};
	// Value of a relocated overflow row, sized to the longest value; and the key it is relocated under.
	std::span<uint8> valueBuffer {};
	std::span<uint8> cleaningKey {};
	// Cleaner position: the victim segment and the next slot of it to examine.
	bool victimActive = false;
	uint64 victimSequence = 0;
	uint32 victimSlot = 0;
	// One mark per snapshot the database holds at most. A mark that is not open is free.
	std::span<SnapshotMark> snapshotMarks {};
	// Catalog root as the last commit published it, and the next tree id it recorded.
	BTree::PageReference committedCatalogRoot {};
	uint32 committedNextTreeId = 1;
	// Catalog root as the batch sees it, which is the committed one when no batch is open.
	BTree::PageReference catalogRoot {};
	uint32 nextTreeId = 1;
	bool batchOpen = false;
	// False after a failed commit: the store then refuses further commits until the database is reopened.
	bool usable = true;
};


}  // namespace EBDB
