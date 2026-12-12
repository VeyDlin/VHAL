#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Database/EBDB/BTree/Node.h>
#include <Utilities/Database/EBDB/BTree/Overflow.h>
#include <Utilities/Database/EBDB/BTree/ReleaseLedger.h>
#include <Utilities/Database/EBDB/DatabaseCleaning.h>
#include <Utilities/Database/EBDB/DatabaseCore.h>
#include <Utilities/Database/EBDB/DatabaseOperations.h>
#include <Utilities/Database/EBDB/Storage/Format.h>
#include <Utilities/Database/EBDB/Storage/SegmentStore.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/Database/EBDB/Storage/SegmentUsage.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>


// The commit of a batch. A commit publishes, in one commit record: the dirty pages of the batch, the live overflow pages, one segment usage
// page that gives the live count of every segment after the commit, and the root payload. Retirement of segments runs after the commit is
// durable, under the rule in RetireSegments.


namespace EBDB::Detail {


// Live pages of the segments after a commit, oldest first, applied from the ledger and the new commit. The usage page the last commit wrote
// is released, and the commit's own pages are added to its segment. Returns the number of entries written into usageNext.
inline Result<std::size_t> BuildUsageTable(
	DatabaseCore& core,
	uint64 commitSegment,
	uint64 commitSequence,
	std::size_t newPages)
{
	const std::size_t slots = core.store.SlotCount();
	const std::span<const uint32> released = core.ledger.Counts();

	// The usage page of the last commit is released by this commit, in its own segment. It is not in the ledger: the ledger is not changed
	// until the commit is certain, so a refusal leaves it as it was.
	std::size_t count = 0;
	for (std::size_t index = 0; index < core.usageCount; index++) {
		if (index >= released.size()) {
			return ResultStatus::dataCorrupted;
		}
		const Storage::UsageEntry& old = core.usageEntries[index];
		const uint64 ledgerRelease = released[index];
		uint64 usageRelease = 0;
		if (core.hasCommittedUsage && old.segmentSequence == core.committedUsageRoot.segmentSequence) {
			usageRelease = 1;
		}
		const uint64 release = ledgerRelease + usageRelease;
		if (release > old.liveCount) {
			return ResultStatus::dataCorrupted;
		}
		if (count >= core.usageNext.size()) {
			return ResultStatus::noSpaceLeftOnDevice;
		}
		Storage::UsageEntry next = old;
		next.liveCount = static_cast<uint32>(old.liveCount - release);
		core.usageNext[count] = next;
		count += 1;
	}

	if (count == 0) {
		core.usageNext[0] = Storage::UsageEntry {commitSegment, 0, 0};
		count = 1;
	} else if (core.usageNext[count - 1].segmentSequence == commitSegment) {
		// The commit's segment is already in the table: its pages are added to its count.
	} else if (core.usageNext[count - 1].segmentSequence < commitSegment) {
		// Segments between the last entry and the commit's segment may be missing: retirement drops a segment that no page is in, and such a
		// segment is below the anchor's start, so the table keeps no entry for it.
		if (count >= core.usageNext.size()) {
			return ResultStatus::noSpaceLeftOnDevice;
		}
		core.usageNext[count] = Storage::UsageEntry {commitSegment, 0, 0};
		count += 1;
	} else {
		return ResultStatus::dataCorrupted;
	}
	Storage::UsageEntry& target = core.usageNext[count - 1];
	target.liveCount += static_cast<uint32>(newPages);
	if (target.liveCount > slots) {
		return ResultStatus::dataCorrupted;
	}

	// Zeroing: an entry whose count went from above zero to zero is zeroed by this commit. An entry above zero is not zeroed. An entry that was
	// zero and stays zero keeps the commit it was zeroed by.
	for (std::size_t index = 0; index < count; index++) {
		Storage::UsageEntry& next = core.usageNext[index];
		const bool wasLive = index < core.usageCount && core.usageEntries[index].liveCount > 0;
		if (next.liveCount > 0) {
			next.zeroedAtCommit = 0;
		} else if (wasLive || index >= core.usageCount) {
			next.zeroedAtCommit = commitSequence;
		} else {
			next.zeroedAtCommit = core.usageEntries[index].zeroedAtCommit;
		}
	}
	return count;
}


// Deletes the segment files that the committed table holds and the commit's table drops. Runs after the commit is durable and the anchor that
// makes those segments retirable is written. A segment that is missing already is not an error. Any other failure is returned, and the
// file stays until the next open removes it (see SweepSegments): the commit is durable, so the store stays usable.
inline ResultStatus RetireSegments(DatabaseCore& core, std::span<const Storage::UsageEntry> nextTable) {
	for (std::size_t index = 0; index < core.usageCount; index++) {
		const uint64 sequence = core.usageEntries[index].segmentSequence;
		bool kept = false;
		for (const Storage::UsageEntry& next : nextTable) {
			if (next.segmentSequence == sequence) {
				kept = true;
			}
		}
		if (kept) {
			continue;
		}
		ResultStatus removed = core.store.RemoveSegment(sequence);
		if (removed != ResultStatus::ok && removed != ResultStatus::notFound && removed != ResultStatus::noSuchFileOrDirectory) {
			return removed;
		}
	}
	return ResultStatus::ok;
}


// The oldest segment file there is once the table is committed: the first entry of the table, or the open segment when the table is empty.
inline uint64 OldestFileOf(std::span<const Storage::UsageEntry> table, uint64 openSegment) {
	return table.empty() ? openSegment : table.front().segmentSequence;
}


// Deletes the segment files below the segment where recovery starts that the committed table does not list. Those are the files that
// retirement could not remove before a cut or a failed removal. Runs at open, after the usage table is adopted. A removal that fails is
// returned to the caller. Files from the start on are left alone: a hole there would stop the next recovery's scan.
inline ResultStatus SweepSegments(DatabaseCore& core) {
	const uint64 recoveryStart = core.store.NewestAnchorStartSequence();
	for (uint64 sequence = core.store.OldestSegmentSequence(); sequence < recoveryStart; sequence++) {
		if (TableHolds(core, sequence)) {
			continue;
		}
		ResultStatus removed = core.store.RemoveSegment(sequence);
		if (removed != ResultStatus::ok && removed != ResultStatus::notFound && removed != ResultStatus::noSuchFileOrDirectory) {
			return removed;
		}
	}
	return ResultStatus::ok;
}


// Positions the pages of the commit in the order they are written: dirty frames first, then the live overflow pages, then the usage page.
inline void AssignPositions(DatabaseCore& core, uint32& dirtyCount, uint32& overflowCount) {
	std::span<FrameState> frames = core.cache.Frames();
	uint32 position = 0;
	for (FrameState& state : frames) {
		if (state.dirty) {
			state.batchPosition = position;
			position += 1;
		}
	}
	dirtyCount = position;
	overflowCount = 0;
	for (BTree::OverflowIndex index = 0; index < core.overflows.Capacity(); index++) {
		BTree::OverflowEntry& entry = core.overflows.Entry(index);
		if (entry.live) {
			entry.batchPosition = dirtyCount + overflowCount;
			overflowCount += 1;
		}
	}
}


// Rewrites the references of the live overflow pages: each names the next page of its chain by address, and the last page names no page.
inline ResultStatus ResolveOverflowLinks(DatabaseCore& core, PageAddress first) {
	for (BTree::OverflowIndex index = 0; index < core.overflows.Capacity(); index++) {
		const BTree::OverflowEntry& entry = core.overflows.Entry(index);
		if (!entry.live) {
			continue;
		}
		std::span<uint8> payload = core.overflows.Payload(index);
		const std::size_t keyLength = ByteConverter::Get<uint16, ByteOrder::little>(payload, 0);
		const std::span<uint8> link = payload.subspan(BTree::OverflowNextOffset(keyLength), BTree::ReferenceBytes);
		if (entry.nextIndex == BTree::NoOverflowIndex) {
			// The last page of a value names no committed page: a pending reference, which the reader checks for.
			PageReference marker;
			marker.pending = true;
			marker.frame = 0;
			BTree::WriteReference(link, marker);
			continue;
		}
		if (entry.nextIndex >= core.overflows.Capacity() || !core.overflows.Entry(entry.nextIndex).live) {
			return ResultStatus::dataCorrupted;
		}
		PageReference next;
		next.address = PageAddress {first.segmentSequence, first.slot + core.overflows.Entry(entry.nextIndex).batchPosition};
		BTree::WriteReference(link, next);
	}
	return ResultStatus::ok;
}


// A user commit carries changes of the batch and is admitted under the reserve. A cleaning commit carries only the relocations of the cleaner:
// it may use every segment of the table, so that the cleaner can always make progress.
enum class CommitKind : uint8 {
	user,
	cleaning,
};


// Commits the batch. Cleaning runs first, so that its relocations are part of the batch. Failures before the commit record is written leave
// the batch open, so the caller may abort it. A failure at or after the record leaves the store unusable. The cleaning outcome is returned
// through cleaning, so that the caller sees how many pages the pass moved.
inline Result<CommitReceipt> CommitBatchPass(DatabaseCore& core, CommitKind kind, CleaningOutcome& cleaning) {
	if (!core.usable) {
		return ResultStatus::ioError;
	}
	if (!core.batchOpen) {
		return ResultStatus::invalidArgument;
	}
	Result<CleaningOutcome> cleaned = CleanBeforeCommit(core);
	if (!cleaned) {
		return cleaned.Error();
	}
	cleaning = *cleaned;

	uint32 dirtyCount = 0;
	uint32 overflowCount = 0;
	AssignPositions(core, dirtyCount, overflowCount);
	if (dirtyCount == 0) {
		core.batchOpen = false;
		CommitReceipt receipt;
		receipt.sequence = core.store.LastCommitSequence();
		return receipt;
	}
	const std::size_t pageCount = static_cast<std::size_t>(dirtyCount) + overflowCount + 1;
	const uint64 predictedSequence = core.store.LastCommitSequence() + 1;

	// The first address the store will use: a roll into a new segment is part of the prediction.
	Result<PageAddress> first = core.store.PredictFirstPageAddress(pageCount, RootPayloadBytes);
	if (!first) {
		return first.Error();
	}
	const uint64 currentSegment = core.store.CurrentSegmentSequence();
	const bool rolls = first->segmentSequence != currentSegment;

	// The usage table this commit publishes. It is built before anything is written, so a refusal leaves the batch as it was.
	Result<std::size_t> entryCount = BuildUsageTable(core, first->segmentSequence, predictedSequence, pageCount);
	if (!entryCount) {
		return entryCount.Error();
	}
	// The checkpoint this commit writes after it is durable, when it rolls, when a victim finished, or when the free segments are at the reserve,
	// moves the anchor to the segment the commit writes into. Retirement runs under that anchor, so the table published here already leaves out
	// the segments the commit retires.
	const bool atReserve = *entryCount + core.config.reservedSegments >= core.config.maximumSegments;
	const bool checkpoints = rolls || cleaning.victimFinished || atReserve;
	const uint64 anchorStart = checkpoints ? first->segmentSequence : core.store.NewestAnchorStartSequence();
	const std::size_t tableCount = DropRetirable(core, core.usageNext.first(*entryCount), anchorStart, first->segmentSequence);
	if (tableCount > core.config.maximumSegments) {
		return ResultStatus::filled;
	}
	// Admission. A user commit that grows the live pages must leave reservedSegments free, counting the segments it retires, or it fails with
	// filled before anything is written. A user commit that does not grow (a delete, an update in place) may take the table to one segment
	// past the reserve: its first reserved segment is for it, and the others are for cleaning commits only. A cleaning commit may use every
	// segment of the table. The usage page counts as one released page once a usage page exists.
	std::size_t releasedPages = core.hasCommittedUsage ? 1 : 0;
	for (const uint32 count : core.ledger.Counts()) {
		releasedPages += count;
	}
	if (kind == CommitKind::user) {
		const bool grows = pageCount > releasedPages;
		if (grows && core.config.maximumSegments - tableCount < core.config.reservedSegments) {
			return ResultStatus::filled;
		}
		if (!grows && tableCount + core.config.reservedSegments > core.config.maximumSegments + 1) {
			return ResultStatus::filled;
		}
	}

	ResultStatus resolved = ResolveOverflowLinks(core, *first);
	if (resolved != ResultStatus::ok) {
		return resolved;
	}
	std::span<FrameState> frames = core.cache.Frames();
	for (std::size_t index = 0; index < frames.size(); index++) {
		if (frames[index].dirty) {
			ResultStatus rewritten = ResolveNodeReferences(core.cache.Payload(static_cast<FrameIndex>(index)), frames[index], core, *first);
			if (rewritten != ResultStatus::ok) {
				return rewritten;
			}
		}
	}
	Result<PageReference> catalogAddress = Resolved(core, *first, core.catalogRoot);
	if (!catalogAddress) {
		return catalogAddress.Error();
	}
	const PageAddress usageAddress {first->segmentSequence, first->slot + dirtyCount + overflowCount};

	EncodeUsagePayload(core.usagePayload, core.usageNext.first(tableCount));

	std::array<uint8, RootPayloadBytes> rootPayload {};
	BTree::WriteReference(std::span<uint8>(rootPayload).first(ReferenceBytes), *catalogAddress);
	PageReference usageReference;
	usageReference.address = usageAddress;
	BTree::WriteReference(std::span<uint8>(rootPayload).subspan(RootUsageRootOffset, ReferenceBytes), usageReference);
	ByteConverter::Put<uint32, ByteOrder::little>(rootPayload, RootNextTreeIdOffset, core.nextTreeId);

	// Page inputs in position order. Dirty frames, then overflow pages, then the usage page.
	for (std::size_t index = 0; index < frames.size(); index++) {
		if (!frames[index].dirty) {
			continue;
		}
		const std::span<const uint8> payload = core.cache.Payload(static_cast<FrameIndex>(index));
		PageInput input;
		input.type = PageType::data;
		input.level = frames[index].level;
		input.objectId = frames[index].objectId;
		input.payload = payload.first(BTree::NodeUsedBytes(payload));
		core.pageInputs[frames[index].batchPosition] = input;
	}
	for (BTree::OverflowIndex index = 0; index < core.overflows.Capacity(); index++) {
		const BTree::OverflowEntry& entry = core.overflows.Entry(index);
		if (!entry.live) {
			continue;
		}
		const std::span<const uint8> payload = core.overflows.Payload(index);
		const std::size_t keyLength = ByteConverter::Get<uint16, ByteOrder::little>(payload, 0);
		PageInput input;
		input.type = PageType::overflow;
		input.level = 0;
		input.objectId = entry.objectId;
		input.payload = payload.first(BTree::OverflowChunkOffset(keyLength) + entry.chunkLength);
		core.pageInputs[entry.batchPosition] = input;
	}
	PageInput usageInput;
	usageInput.type = PageType::usage;
	usageInput.level = 0;
	usageInput.objectId = Storage::UsageObjectId;
	usageInput.payload = core.usagePayload;
	core.pageInputs[dirtyCount + overflowCount] = usageInput;

	Result<CommitReceipt> receipt = core.store.Commit(core.pageInputs.first(pageCount), rootPayload);
	if (!receipt) {
		core.usable = false;
		return receipt.Error();
	}
	if (receipt->segmentSequence != first->segmentSequence || receipt->firstSlot != first->slot || receipt->sequence != predictedSequence) {
		core.usable = false;
		return ResultStatus::dataCorrupted;
	}

	// The commit is durable. The batch's pages become committed, its usage table is the one the store holds, and the batch is closed.
	for (std::size_t index = 0; index < frames.size(); index++) {
		if (frames[index].dirty) {
			const uint32 slot = first->slot + frames[index].batchPosition;
			const FrameIndex frame = static_cast<FrameIndex>(index);
			core.cache.MarkCommitted(
				frame,
				PageAddress {first->segmentSequence, slot},
				receipt->sequence,
				BTree::NodeUsedBytes(core.cache.Payload(frame)));
		}
	}
	core.overflows.Clear();
	core.committedUsageRoot = usageAddress;
	core.hasCommittedUsage = true;
	core.committedCatalogRoot = *catalogAddress;
	core.catalogRoot = *catalogAddress;
	core.committedNextTreeId = core.nextTreeId;
	core.batchOpen = false;

	// The checkpoint comes first: the anchor it writes is what makes the segments before the new start retirable, and it records the oldest
	// file that may still exist. Then the files are deleted, and the table the commit published becomes the committed one.
	if (checkpoints) {
		core.store.SetOldestSegmentSequence(core.oldestFile);
		ResultStatus checkpointed = core.store.Checkpoint();
		if (checkpointed != ResultStatus::ok) {
			core.usable = false;
			return *receipt;
		}
	}
	ResultStatus retired = RetireSegments(core, core.usageNext.first(tableCount));
	std::ranges::copy(core.usageNext.first(tableCount), core.usageEntries.begin());
	core.usageCount = tableCount;
	BeginLedger(core);
	if (retired != ResultStatus::ok) {
		core.removalFailed = true;
	} else if (!core.removalFailed) {
		core.oldestFile = OldestFileOf(core.usageEntries.first(core.usageCount), core.store.CurrentSegmentSequence());
	}
	CommitReceipt result = *receipt;
	result.retirementFailed = retired != ResultStatus::ok;
	return result;
}


// Commits the batch. A commit that is refused gives back the relocations of its cleaning, so the cleaner's place is restored with them: the
// next attempt cleans the same pages, instead of skipping them.
inline Result<CommitReceipt> CommitBatch(DatabaseCore& core, CommitKind kind, CleaningOutcome& cleaning) {
	const CleanerPlace place = SaveCleanerPlace(core);
	Result<CommitReceipt> receipt = CommitBatchPass(core, kind, cleaning);
	if (!receipt) {
		RestoreCleanerPlace(core, place);
	}
	return receipt;
}


// Cleaning before a batch opens, while the store is under pressure. Each cleaning commit is a batch with no user change, so no frame holds a
// change of the user and the commit may relocate as many live pages of the victim as the frames hold. The commits repeat until the victim
// retires. The loop stops when the store leaves pressure, when no victim can be chosen, when an open snapshot keeps the victim's segment (its
// copies could not retire; the choice never picks such a segment, so this is a victim chosen before the snapshot opened), when a commit moves
// no page, when the victim finishes but its segment is still in the table, or after maximumSegments commits. A cleaning commit that admission
// refuses with filled wrote nothing, so the loop ends and Begin goes on. A commit that fails after it has written anything is returned, and
// the store is unusable.
inline ResultStatus CleanBeforeBatch(DatabaseCore& core) {
	for (std::size_t commits = 0; commits < core.config.maximumSegments; commits++) {
		if (!UnderPressure(core)) {
			break;
		}
		if (core.victimActive && !TableHolds(core, core.victimSequence)) {
			core.victimActive = false;
		}
		if (!core.victimActive && !ChooseFewestLive(core)) {
			break;
		}
		if (SnapshotKeepsVictim(core)) {
			break;
		}
		core.batchOpen = true;
		BeginLedger(core);
		CleaningOutcome cleaning;
		Result<CommitReceipt> committed = CommitBatch(core, CommitKind::cleaning, cleaning);
		if (!committed) {
			if (core.batchOpen) {
				AbortBatch(core);
			}
			// A cleaning commit is refused only when its table passes maximumSegments: it rolls into a new segment while the table is full and
			// no segment retires in the same commit. Probes of the store at 4 to 8 segments, with inline and overflow values and frames of 16
			// and 32, reached a table of maximumSegments entries, but no cleaning commit was refused. No test reaches this branch yet.
			if (core.usable && committed.Error() == ResultStatus::filled) {
				break;
			}
			return committed.Error();
		}
		if (cleaning.relocated == 0) {
			break;
		}
		if (cleaning.victimFinished && TableHolds(core, core.victimSequence)) {
			break;
		}
	}
	return ResultStatus::ok;
}


// Reads the usage table that the usage reference of the root names, and checks it against the store (see DecodeUsagePayload). Used at open,
// before any batch.
inline ResultStatus RestoreUsage(DatabaseCore& core, const PageReference& usageRoot) {
	if (usageRoot.pending) {
		return ResultStatus::dataCorrupted;
	}
	Result<PageInfo> info = core.store.ReadPageWithInfo(usageRoot.address, core.usagePayload);
	if (!info) {
		return info.Error();
	}
	if (info->type != PageType::usage || info->objectId != Storage::UsageObjectId) {
		return ResultStatus::dataCorrupted;
	}
	std::size_t count = 0;
	ResultStatus decoded = Storage::DecodeUsagePayload(
		core.usagePayload.first(info->payloadLength),
		core.store.SlotCount(),
		core.store.LastCommitSequence(),
		core.usageEntries,
		count);
	if (decoded != ResultStatus::ok) {
		return decoded;
	}
	core.usageCount = count;
	core.committedUsageRoot = usageRoot.address;
	core.hasCommittedUsage = true;
	return ResultStatus::ok;
}


}  // namespace EBDB::Detail
