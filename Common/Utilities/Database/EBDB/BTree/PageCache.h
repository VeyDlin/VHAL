#pragma once
#include <Utilities/Database/EBDB/Storage/SegmentStore.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>


// The page cache of the tree: a fixed set of frames carved from the arena. A frame holds the payload of one page, either a committed page
// that was read from the store, or a dirty page of the open batch. The bookkeeping of each frame is a FrameState, kept beside the payloads.


namespace EBDB::BTree {


// Index of a frame in the page cache.
using FrameIndex = uint32;


// Bookkeeping of one frame. The page bytes live in the cache's payload area, at the frame's index.
struct FrameState {
	// Where the committed page lives. Meaningless while the frame is dirty.
	PageAddress address {};
	// Commit sequence of the commit that wrote the page the frame holds. Zero while the frame is dirty.
	uint64 commitSequence = 0;
	// Value of the cache's clock at the last use, for least-recently-used eviction.
	uint64 lastUse = 0;
	uint32 objectId = 0;
	// Readers and writers currently holding the frame. Only clean frames are evicted, and only with no pins.
	uint32 pins = 0;
	// Position of a dirty frame among the dirty frames of the commit being written. Set by the commit.
	uint32 batchPosition = 0;
	// Page header fields of a clean frame, as read from the store. A node is checked against them before use.
	std::size_t payloadLength = 0;
	PageType pageType = PageType::data;
	uint8 level = 0;
	bool occupied = false;
	bool dirty = false;
	// True once a clean frame's node has passed ValidateNode. Frames read from the store start unvalidated.
	bool validated = false;
	// What the passing check was run for: the object the node was checked against, and whether the leaf value rule ran.
	// A frame cached by one tree can be reached by another, so a check counts only for the same object and rule.
	uint32 validatedObjectId = 0;
	bool validatedWithLeafRule = false;
};


// Fixed set of frames carved from the arena. Clean frames cache committed pages and are evicted least recently used when a page is
// needed and no frame is free. Dirty frames hold the pages of the open batch: they are never evicted, and they stay until the batch
// commits (they become clean) or aborts (they are discarded).
class PageCache {
private:
	std::span<FrameState> frames {};
	std::span<uint8> payloads {};
	std::size_t framePayloadBytes = 0;
	uint32 dirtyCount = 0;
	uint64 clock = 0;


public:
	inline PageCache(std::span<FrameState> frameStates, std::span<uint8> payloadArea, std::size_t payloadBytesPerFrame) :
		frames(frameStates),
		payloads(payloadArea),
		framePayloadBytes(payloadBytesPerFrame)
	{
	}


	// True when a step that needs dirtyFrames new dirty frames and pinnedFrames pinned frames fits beside the dirty frames already in the
	// cache. Operations check this before they change anything, so a shortage never leaves a half-made change.
	bool HasRoom(std::size_t dirtyFrames, std::size_t pinnedFrames) const {
		return static_cast<std::size_t>(dirtyCount) + dirtyFrames + pinnedFrames <= frames.size();
	}


	// Pins the committed page at address, reading it from the store when it is not cached. Fails with noMemory when every frame is dirty
	// or pinned.
	Result<FrameIndex> PinCommitted(SegmentStore& store, PageAddress address) {
		for (std::size_t index = 0; index < frames.size(); index++) {
			FrameState& state = frames[index];
			if (state.occupied && !state.dirty && state.address == address) {
				state.pins += 1;
				state.lastUse = ++clock;
				return static_cast<FrameIndex>(index);
			}
		}

		Result<FrameIndex> victim = ObtainFreeFrame();
		if (!victim) {
			return victim.Error();
		}
		Result<PageInfo> info = store.ReadPageWithInfo(address, Payload(*victim));
		if (!info) {
			return info.Error();
		}

		FrameState& state = frames[*victim];
		state.occupied = true;
		state.dirty = false;
		state.address = address;
		state.commitSequence = info->commitSequence;
		state.objectId = info->objectId;
		state.level = info->level;
		state.pageType = info->type;
		state.payloadLength = info->payloadLength;
		state.validated = false;
		state.pins = 1;
		state.lastUse = ++clock;
		return *victim;
	}


	// Pins a frame that is already held, dirty or clean.
	void Pin(FrameIndex frame) {
		frames[frame].pins += 1;
		frames[frame].lastUse = ++clock;
	}


	// Records that a clean frame's node has been checked for objectId, with or without the leaf value rule.
	void MarkValidated(FrameIndex frame, uint32 objectId, bool withLeafRule) {
		FrameState& state = frames[frame];
		state.validated = true;
		state.validatedObjectId = objectId;
		state.validatedWithLeafRule = withLeafRule;
	}


	void Unpin(FrameIndex frame) {
		frames[frame].pins -= 1;
	}


	// A new dirty frame with a zeroed payload, not pinned.
	Result<FrameIndex> CreateDirty(uint8 level, uint32 objectId) {
		Result<FrameIndex> frame = ObtainFreeFrame();
		if (!frame) {
			return frame.Error();
		}

		FrameState& state = frames[*frame];
		state.occupied = true;
		state.dirty = true;
		state.level = level;
		state.objectId = objectId;
		state.lastUse = ++clock;
		dirtyCount += 1;
		std::ranges::fill(Payload(*frame), uint8 {0});
		return *frame;
	}


	// Drops a dirty frame that the batch no longer references. The frame must not be pinned.
	void Discard(FrameIndex frame) {
		if (!frames[frame].dirty) {
			return;
		}
		frames[frame] = FrameState {};
		dirtyCount -= 1;
	}


	// Turns a dirty frame into a clean one that holds the page the commit wrote at address. payloadLength is the payload length the commit
	// stored, which a later read of the frame is checked against.
	void MarkCommitted(FrameIndex frame, PageAddress address, uint64 commitSequence, std::size_t payloadLength) {
		FrameState& state = frames[frame];
		state.dirty = false;
		state.address = address;
		state.commitSequence = commitSequence;
		state.batchPosition = 0;
		// The header fields a later read is checked against are the ones the commit stored.
		state.payloadLength = payloadLength;
		state.pageType = PageType::data;
		// The frame holds exactly what the commit wrote, which the batch built and checked itself. The leaf value rule is not recorded for
		// it, so a catalog leaf is still checked once against that rule before a reader trusts it.
		state.validated = true;
		state.validatedObjectId = state.objectId;
		state.validatedWithLeafRule = false;
		dirtyCount -= 1;
	}


	std::span<uint8> Payload(FrameIndex frame) {
		return payloads.subspan(static_cast<std::size_t>(frame) * framePayloadBytes, framePayloadBytes);
	}


	std::span<const uint8> Payload(FrameIndex frame) const {
		return std::span<const uint8>(payloads).subspan(static_cast<std::size_t>(frame) * framePayloadBytes, framePayloadBytes);
	}


	const FrameState& State(FrameIndex frame) const {
		return frames[frame];
	}


	std::span<FrameState> Frames() {
		return frames;
	}


	uint32 DirtyCount() const {
		return dirtyCount;
	}


private:
	// A free frame, or the least recently used clean unpinned frame, which is emptied first.
	Result<FrameIndex> ObtainFreeFrame() {
		std::optional<std::size_t> victim;
		for (std::size_t index = 0; index < frames.size(); index++) {
			const FrameState& state = frames[index];
			if (!state.occupied) {
				return static_cast<FrameIndex>(index);
			}
			const bool evictable = !state.dirty && state.pins == 0;
			if (evictable && (!victim || state.lastUse < frames[*victim].lastUse)) {
				victim = index;
			}
		}
		if (!victim) {
			return ResultStatus::outOfMemory;
		}
		frames[*victim] = FrameState {};
		return static_cast<FrameIndex>(*victim);
	}
};


}  // namespace EBDB::BTree
