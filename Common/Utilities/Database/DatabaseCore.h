#pragma once
#include <Utilities/Database/BTree/Node.h>
#include <Utilities/Database/BTree/PageCache.h>
#include <Utilities/Database/Config.h>
#include <Utilities/Database/Storage/SegmentStore.h>
#include <Utilities/Database/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <cstddef>
#include <span>


namespace EBDB {


// The state of one open database. It is placed in the arena at open; Database refers to it by pointer. The fields of the catalog and the
// batch are described where they are used in DatabaseOperations.h.
struct DatabaseCore {
	Config config {};
	SegmentStore store;
	BTree::PageCache cache;
	// One node image, for the tree code. Twice a frame payload plus a key, see BTree::TreeContext.
	std::span<uint8> staging {};
	// One key, for the separator of a split and for the catalog scan.
	std::span<uint8> separator {};
	// Value read from the catalog, sized to the longest inline value.
	std::span<uint8> lookupValue {};
	// Catalog value being written, sized to the longest inline value.
	std::span<uint8> entryValue {};
	// Page inputs of a commit, one per frame.
	std::span<PageInput> pageInputs {};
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
