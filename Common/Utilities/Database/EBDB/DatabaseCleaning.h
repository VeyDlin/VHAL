#pragma once
#include <Utilities/Database/EBDB/BTree/Node.h>
#include <Utilities/Database/EBDB/BTree/Overflow.h>
#include <Utilities/Database/EBDB/BTree/Tree.h>
#include <Utilities/Database/EBDB/DatabaseCore.h>
#include <Utilities/Database/EBDB/DatabaseOperations.h>
#include <Utilities/Database/EBDB/Storage/SegmentStore.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/Database/EBDB/Storage/SegmentUsage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <span>


// Cleaning. When the segments the store tracks leave fewer than cleanThreshold free segments, each commit relocates up to
// cleanPagesPerCommit live pages out of one victim segment. A victim is chosen by the cost-benefit score (1 - u) * age / (1 + u), where u
// is the live fraction of the segment and age is the number of segments since it was written; the highest score wins. Only segments with
// live pages are candidates, never the segment the commit writes into, and never a segment that an open snapshot keeps.
//
// Liveness is decided by lookup, not by a stored key. A node is live when the search from the tree's root reaches its address at its level;
// the search follows only pages the tree reaches, so a dropped subtree is never read. An overflow page is live when the chain of its row
// still names it. Relocation copies the node along the path the search found, or rewrites the row's value; both count the old page as
// released in the ledger, so the usage table stays exact.


namespace EBDB::Detail {


// Whether an open snapshot can still read the segment of the entry. A snapshot reaches a segment that is not newer than the segment it was
// opened in, when the segment still holds pages or was emptied after the snapshot's commit. A segment born after a snapshot is never reached.
inline bool SnapshotReaches(const DatabaseCore& core, const Storage::UsageEntry& entry) {
	for (const SnapshotMark& mark : core.snapshotMarks) {
		if (!mark.open || entry.segmentSequence > mark.segmentSequence) {
			continue;
		}
		if (entry.liveCount > 0 || entry.zeroedAtCommit > mark.commitSequence) {
			return true;
		}
	}
	return false;
}


// Whether an open snapshot keeps the segment once it is emptied. A segment that is emptied by a later commit is reached by every snapshot
// opened in that segment or a later one, so such a snapshot keeps the segment whatever its live pages are now.
inline bool SnapshotKeepsSegment(const DatabaseCore& core, uint64 segmentSequence) {
	for (const SnapshotMark& mark : core.snapshotMarks) {
		if (mark.open && segmentSequence <= mark.segmentSequence) {
			return true;
		}
	}
	return false;
}


// Gives up the active victim when an open snapshot keeps its segment, and returns true. The copies the cleaner would make could not retire
// while the snapshot is open, so they would only eat the reserve. The cleaning before a batch and the cleaning of a commit both use this rule.
inline bool SnapshotKeepsVictim(DatabaseCore& core) {
	if (!SnapshotKeepsSegment(core, core.victimSequence)) {
		return false;
	}
	core.victimActive = false;
	return true;
}


// Whether the segment of the entry may be deleted. It holds no live page, lies before the newest anchor's start (so recovery never scans it),
// is not the segment the store writes into, and no open snapshot reaches it. The rule is the same at every commit and does not depend on the
// entries around it: a segment that is not retirable stays, and the holes it leaves are below the anchor's start.
inline bool Retirable(const DatabaseCore& core, const Storage::UsageEntry& entry, uint64 anchorStart, uint64 currentSegment) {
	return entry.liveCount == 0
		&& entry.segmentSequence < anchorStart
		&& entry.segmentSequence != currentSegment
		&& !SnapshotReaches(core, entry);
}


// Whether the committed usage table holds an entry for the segment.
inline bool TableHolds(const DatabaseCore& core, uint64 segmentSequence) {
	for (std::size_t index = 0; index < core.usageCount; index++) {
		if (core.usageEntries[index].segmentSequence == segmentSequence) {
			return true;
		}
	}
	return false;
}


// The entries the table keeps, judged against the newest anchor as it stands. Used before a commit, to know how much room the store has.
inline std::size_t RetainedCount(const DatabaseCore& core) {
	const uint64 anchorStart = core.store.NewestAnchorStartSequence();
	const uint64 current = core.store.CurrentSegmentSequence();
	std::size_t kept = 0;
	for (std::size_t index = 0; index < core.usageCount; index++) {
		if (!Retirable(core, core.usageEntries[index], anchorStart, current)) {
			kept += 1;
		}
	}
	return kept;
}


// Whether the store is under pressure: at most reservedSegments + 1 segments are free after the retirable entries are counted. Under pressure
// the cleaner empties one victim whole, and Begin cleans before a batch opens.
inline bool UnderPressure(const DatabaseCore& core) {
	const std::size_t tracked = RetainedCount(core);
	const std::size_t free = core.config.maximumSegments > tracked ? core.config.maximumSegments - tracked : 0;
	return free <= core.config.reservedSegments + 1;
}


// Drops the retirable entries from the table and keeps the order of the others. The kept entries take the front of the table, and their
// number is returned. The holes this leaves are below the anchor's start, so they are normal.
inline std::size_t DropRetirable(
	const DatabaseCore& core,
	std::span<Storage::UsageEntry> table,
	uint64 anchorStart,
	uint64 currentSegment)
{
	std::size_t kept = 0;
	for (std::size_t index = 0; index < table.size(); index++) {
		if (Retirable(core, table[index], anchorStart, currentSegment)) {
			continue;
		}
		table[kept] = table[index];
		kept += 1;
	}
	return kept;
}


// The live pages of the entry at a table position once this batch's releases are counted: the table's count less the pages the batch has
// released from it. A victim that the batch has already emptied is therefore not chosen again before the commit publishes the table.
inline uint64 EffectiveLive(const DatabaseCore& core, std::size_t position) {
	const std::span<const uint32> counts = core.ledger.Counts();
	const uint64 live = core.usageEntries[position].liveCount;
	const uint64 released = position < counts.size() ? counts[position] : 0;
	return released >= live ? 0 : live - released;
}


// The victim with the highest score among the segments that hold live pages, are not the current one, and that no open snapshot keeps. A kept
// segment is never a candidate, because the cleaner would give it up before it moved a page. Ties keep the older segment. Returns false when
// no segment qualifies. The comparison is in integers: (slots - live) * age / (slots + live) is compared by cross-multiplying.
inline bool ChooseVictim(DatabaseCore& core) {
	const uint64 current = core.store.CurrentSegmentSequence();
	const uint64 slots = core.store.SlotCount();
	bool found = false;
	uint64 bestSequence = 0;
	uint64 bestNumerator = 0;
	uint64 bestDenominator = 1;
	for (std::size_t index = 0; index < core.usageCount; index++) {
		const Storage::UsageEntry& entry = core.usageEntries[index];
		const uint64 live = EffectiveLive(core, index);
		if (entry.segmentSequence == current || live == 0 || live > slots || SnapshotKeepsSegment(core, entry.segmentSequence)) {
			continue;
		}
		const uint64 age = current - entry.segmentSequence;
		const uint64 numerator = (slots - live) * age;
		const uint64 denominator = slots + live;
		// numerator / denominator > bestNumerator / bestDenominator, without division.
		if (!found || numerator * bestDenominator > bestNumerator * denominator) {
			found = true;
			bestSequence = entry.segmentSequence;
			bestNumerator = numerator;
			bestDenominator = denominator;
		}
	}
	if (!found) {
		return false;
	}
	core.victimActive = true;
	core.victimSequence = bestSequence;
	core.victimSlot = 0;
	return true;
}


// The victim under pressure: the segment with the fewest live pages, among the segments that hold live pages, are not the current one, and that
// no open snapshot keeps. Entries are in sequence order, so a tie keeps the older segment. Returns false when no segment qualifies.
inline bool ChooseFewestLive(DatabaseCore& core) {
	const uint64 current = core.store.CurrentSegmentSequence();
	const uint64 slots = core.store.SlotCount();
	bool found = false;
	uint64 bestSequence = 0;
	uint64 bestLive = 0;
	for (std::size_t index = 0; index < core.usageCount; index++) {
		const Storage::UsageEntry& entry = core.usageEntries[index];
		const uint64 live = EffectiveLive(core, index);
		if (entry.segmentSequence == current || live == 0 || live > slots || SnapshotKeepsSegment(core, entry.segmentSequence)) {
			continue;
		}
		if (!found || live < bestLive) {
			found = true;
			bestSequence = entry.segmentSequence;
			bestLive = live;
		}
	}
	if (!found) {
		return false;
	}
	core.victimActive = true;
	core.victimSequence = bestSequence;
	core.victimSlot = 0;
	return true;
}


// Whether the overflow chain of descriptor names the committed page at address. The chain is walked from its first page, and every page
// is read through the checked reader, so a damaged chain fails rather than answering.
inline Result<bool> ChainNames(
	BTree::TreeContext& context,
	std::span<const uint8> descriptor,
	std::span<const uint8> key,
	PageAddress address)
{
	const PageReference head = BTree::DescriptorFirst(descriptor);
	if (head.pending) {
		return false;
	}
	std::size_t remaining = BTree::DescriptorTotal(descriptor);
	PageAddress cursor = head.address;
	while (remaining > 0) {
		if (cursor == address) {
			return true;
		}
		Result<BTree::Detail::ChainPage> page = BTree::Detail::ReadCommittedChainPage(
			context,
			cursor,
			key,
			remaining,
			std::span<uint8> {});
		if (!page) {
			return page.Error();
		}
		remaining -= page->chunkLength;
		if (remaining > 0) {
			if (page->next.pending) {
				return ResultStatus::dataCorrupted;
			}
			cursor = page->next.address;
		}
	}
	return false;
}


// Outcome of relocating one page of the victim. Unreached: the tree no longer names the page, so it is dead. NoRoom: the batch has no frames
// for the rewrite; nothing was changed, and the cleaner keeps its place in the victim for a later commit.
enum class RelocationStatus : uint8 {
	moved,
	unreached,
	noRoom,
};


// Relocates a committed node of the victim if a search reaches it.
inline Result<RelocationStatus> RelocateNodeOf(DatabaseCore& core, PageAddress address, const PageInfo& info) {
	const bool catalog = info.objectId == CatalogObjectId;
	PageReference root = core.catalogRoot;
	std::optional<CatalogEntry> entry;
	if (!catalog) {
		Result<CatalogEntry> found = LookUpEntry(core, info.objectId);
		if (!found) {
			return found.Error();
		}
		entry = *found;
		root = found->root;
	}
	BTree::TreeContext context = ContextFor(core, info.objectId);

	Result<std::size_t> treeLevels = BTree::LevelCount(context, root);
	if (!treeLevels) {
		return treeLevels.Error();
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	if (AdmitMutation(core, *treeLevels, *catalogLevels) != ResultStatus::ok) {
		return RelocationStatus::noRoom;
	}

	// The search reads only the nodes the tree reaches, and changes nothing when the page is not one of them.
	Result<std::optional<PageReference>> relocated = BTree::RelocateCommittedNode(context, root, address, info.level);
	if (!relocated) {
		return relocated.Error();
	}
	if (!relocated->has_value()) {
		return RelocationStatus::unreached;
	}
	const PageReference newRoot = **relocated;
	if (catalog) {
		core.catalogRoot = newRoot;
		return RelocationStatus::moved;
	}
	if (!(newRoot == root)) {
		ResultStatus stored = StoreCatalogEntry(core, info.objectId, entry->kind, entry->name, newRoot, true);
		if (stored != ResultStatus::ok) {
			return stored;
		}
	}
	return RelocationStatus::moved;
}


// Relocates a committed overflow page of the victim when its row still names it: the value is read and written again, which copies the
// whole chain. The key is copied into cleaningKey first, because the value is read through buffers the write reuses.
inline Result<RelocationStatus> RelocateOverflowOf(DatabaseCore& core, PageAddress address, const PageInfo& info, std::span<const uint8> page) {
	const std::size_t keyLength = ByteConverter::Get<uint16, ByteOrder::little>(page, 0);
	if (keyLength == 0 || keyLength > core.config.maximumKeyBytes || page.size() < BTree::OverflowChunkOffset(keyLength)) {
		return ResultStatus::dataCorrupted;
	}
	std::ranges::copy(page.subspan(BTree::OverflowKeyLengthBytes, keyLength), core.cleaningKey.begin());
	const std::span<const uint8> key = core.cleaningKey.first(keyLength);

	const TreeId tree = info.objectId;
	Result<CatalogEntry> entry = LookUpEntry(core, tree);
	if (!entry) {
		return entry.Error();
	}
	std::array<uint8, BTree::OverflowDescriptorBytes> descriptor {};
	Result<std::optional<BTree::StoredValue>> stored = BTree::LookupStored(
		ContextFor(core, tree),
		entry->root,
		key,
		core.lookupValue,
		descriptor);
	if (!stored) {
		return stored.Error();
	}
	if (!stored->has_value() || !(*stored)->overflow) {
		return RelocationStatus::unreached;
	}
	BTree::TreeContext context = ContextFor(core, tree);
	Result<bool> named = ChainNames(context, descriptor, key, address);
	if (!named) {
		return named.Error();
	}
	if (!*named) {
		return RelocationStatus::unreached;
	}

	// A total above the largest value is corrupt. It must be refused before it sizes the span: a span past the buffer is undefined
	// behaviour, and the length check of the reader compares the span with the total it was built from, so it cannot catch this.
	const std::size_t total = BTree::DescriptorTotal(descriptor);
	if (total > core.config.maximumValueBytes) {
		return ResultStatus::dataCorrupted;
	}
	Result<std::size_t> read = BTree::ReadOverflowValue(context, descriptor, key, core.valueBuffer.first(total));
	if (!read) {
		return read.Error();
	}
	Result<std::size_t> treeLevels = BTree::LevelCount(context, entry->root);
	if (!treeLevels) {
		return treeLevels.Error();
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	if (AdmitMutation(core, *treeLevels, *catalogLevels) != ResultStatus::ok) {
		return RelocationStatus::noRoom;
	}
	// The rewrite needs overflow pages of the batch. When the batch has no room for them, the value stays where it is.
	const std::size_t chainPages = ChainPagesFor(core.config, key.size(), total);
	if (core.overflows.Capacity() - core.overflows.LiveCount() < chainPages) {
		return RelocationStatus::noRoom;
	}
	ResultStatus written = WriteRow(core, tree, key, core.valueBuffer.first(total), true);
	if (written != ResultStatus::ok) {
		return written;
	}
	return RelocationStatus::moved;
}


// What a cleaning pass did: the pages it relocated, and whether it finished a victim, which leaves that segment without live pages once the
// commit is durable.
struct CleaningOutcome {
	std::size_t relocated = 0;
	bool victimFinished = false;
};


// The cleaner's place in its victim. A batch that is refused gives its relocations back, so the place goes back with them.
struct CleanerPlace {
	bool active = false;
	uint64 sequence = 0;
	uint32 slot = 0;
};


inline CleanerPlace SaveCleanerPlace(const DatabaseCore& core) {
	CleanerPlace place;
	place.active = core.victimActive;
	place.sequence = core.victimSequence;
	place.slot = core.victimSlot;
	return place;
}


inline void RestoreCleanerPlace(DatabaseCore& core, const CleanerPlace& place) {
	core.victimActive = place.active;
	core.victimSequence = place.sequence;
	core.victimSlot = place.slot;
}


// Relocates the live pages of the victim, from its next slot: up to cleanPagesPerCommit of them outside pressure, and all of them under
// pressure, where the victim is the one with the fewest live pages. The victim ends when its slots are done. A step that finds no room in the
// cache stops the pass without failing the commit, and the cleaner keeps its place for the next commit. The victim choice never picks a segment
// an open snapshot keeps, so a victim is given up here only when it was chosen before the snapshot opened. Such a victim is given up before
// any page of it moves, as the cleaning before a batch does.
inline Result<CleaningOutcome> CleanBeforeCommit(DatabaseCore& core) {
	CleaningOutcome outcome;
	// A victim that an earlier commit retired has no live page left and its file is gone, so the cleaner stops in it.
	if (core.victimActive && !TableHolds(core, core.victimSequence)) {
		core.victimActive = false;
	}
	const std::size_t tracked = RetainedCount(core);
	const std::size_t free = core.config.maximumSegments > tracked ? core.config.maximumSegments - tracked : 0;
	// Under pressure the store is at its reserve. The commit then cleans one victim, the one with the fewest live pages, and relocates all of
	// its live pages in this commit, so that the victim empties and retires right after it.
	const bool pressure = UnderPressure(core);
	if (!core.victimActive && !pressure && free >= core.config.cleanThreshold) {
		return outcome;
	}
	const std::size_t limit = pressure ? std::numeric_limits<std::size_t>::max() : core.config.cleanPagesPerCommit;

	// When a victim finishes, the next one is taken while the store is still below the threshold, so that a commit which needs room is not
	// left without any relocation. At most maximumSegments victims are taken here, which bounds the work when no victim can be emptied.
	std::size_t relocated = 0;
	std::size_t victimsTaken = 0;
	const uint32 slots = core.store.SlotCount();
	while (relocated < limit) {
		if (!core.victimActive) {
			if (pressure && outcome.victimFinished) {
				break;
			}
			const bool needed = pressure || free < core.config.cleanThreshold;
			if (!needed || victimsTaken >= core.config.maximumSegments) {
				break;
			}
			const bool chosen = pressure ? ChooseFewestLive(core) : ChooseVictim(core);
			if (!chosen) {
				break;
			}
			victimsTaken += 1;
		}
		if (SnapshotKeepsVictim(core)) {
			break;
		}
		if (core.victimSlot >= slots) {
			core.victimActive = false;
			outcome.victimFinished = true;
			continue;
		}
		const PageAddress address {core.victimSequence, core.victimSlot};
		Result<SlotInspection> inspection = core.store.InspectSlot(address, core.staging);
		if (!inspection) {
			return inspection.Error();
		}
		if (inspection->kind == SlotKind::empty) {
			core.victimActive = false;
			outcome.victimFinished = true;
			continue;
		}
		if (inspection->kind == SlotKind::record) {
			core.victimSlot += static_cast<uint32>(inspection->recordSlots);
			continue;
		}
		core.victimSlot += 1;
		const PageInfo info = inspection->info;
		std::optional<RelocationStatus> status;
		if (info.type == PageType::data) {
			Result<RelocationStatus> moved = RelocateNodeOf(core, address, info);
			if (!moved) {
				return moved.Error();
			}
			status = *moved;
		} else if (info.type == PageType::overflow) {
			const std::span<const uint8> page = std::span<const uint8>(core.staging).first(info.payloadLength);
			Result<RelocationStatus> moved = RelocateOverflowOf(core, address, info, page);
			if (!moved) {
				return moved.Error();
			}
			status = *moved;
		}
		if (status && *status == RelocationStatus::noRoom) {
			// The page is still live and nothing changed: the cleaner stays on it for a later commit.
			core.victimSlot = address.slot;
			break;
		}
		if (status && *status == RelocationStatus::moved) {
			relocated += 1;
		}
	}
	outcome.relocated = relocated;
	return outcome;
}


}  // namespace EBDB::Detail
