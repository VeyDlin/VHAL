#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Database/EBDB/BTree/Node.h>
#include <Utilities/Database/EBDB/BTree/Overflow.h>
#include <Utilities/Database/EBDB/BTree/PageCache.h>
#include <Utilities/Database/EBDB/BTree/ReleaseLedger.h>
#include <Utilities/Database/EBDB/BTree/Tree.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/DatabaseCore.h>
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
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>


// The operations of the database on its core: layout of the arena, the catalog, the write and read paths of a batch. The commit, the usage
// table and the cleaner are in DatabaseCommit.h and DatabaseCleaning.h. Database.h is the public face.


namespace EBDB::Detail {


using BTree::FrameIndex;
using BTree::FrameState;
using BTree::PageReference;
using BTree::ReferenceBytes;


// Regions of the arena start on this boundary, and so does the arena itself.
inline constexpr std::size_t ArenaAlignment = 16;

// The batch needs room for a path and a catalog update at once, which a few frames do not give.
inline constexpr std::size_t MinimumFrameCount = 16;

// Tree ids are the catalog keys, as big-endian integers so that the catalog orders them by id.
inline constexpr std::size_t CatalogKeyBytes = 4;
inline constexpr std::size_t CatalogValueHeaderBytes = 2;
inline constexpr std::size_t MaximumTreeNameBytes = 64;
inline constexpr uint32 CatalogObjectId = 0U;

// Largest value a configuration may allow, so that a value length fits the overflow descriptor and the segment accounting.
inline constexpr std::size_t MaximumValueLimitBytes = std::size_t {1U} << 20U;

// The root payload of every commit: the catalog root (12 bytes), the usage root (12 bytes), the next tree id (4 bytes) and four reserved
// bytes.
inline constexpr std::size_t RootPayloadBytes = 32;
inline constexpr std::size_t RootUsageRootOffset = 12;
inline constexpr std::size_t RootNextTreeIdOffset = 24;


struct Layout {
	std::size_t coreOffset = 0;
	std::size_t storeOffset = 0;
	std::size_t storeBytes = 0;
	std::size_t frameStateOffset = 0;
	std::size_t payloadOffset = 0;
	std::size_t framePayloadBytes = 0;
	std::size_t stagingOffset = 0;
	std::size_t stagingBytes = 0;
	std::size_t separatorOffset = 0;
	std::size_t lookupOffset = 0;
	std::size_t entryOffset = 0;
	std::size_t pageInputOffset = 0;
	std::size_t overflowEntryOffset = 0;
	std::size_t overflowWorkspaceOffset = 0;
	std::size_t chainIndexOffset = 0;
	std::size_t usageEntryOffset = 0;
	std::size_t usageNextOffset = 0;
	std::size_t releaseOffset = 0;
	std::size_t usagePayloadOffset = 0;
	std::size_t valueBufferOffset = 0;
	std::size_t cleaningKeyOffset = 0;
	std::size_t nameOffset = 0;
	std::size_t snapshotOffset = 0;
	std::size_t totalBytes = 0;
};


struct CatalogEntry {
	TreeKind kind = TreeKind::ordered;
	std::span<const uint8> name {};
	PageReference root {};
};


inline std::size_t AlignUp(std::size_t value) {
	return (value + ArenaAlignment - 1) / ArenaAlignment * ArenaAlignment;
}


// Reserves bytes at the next aligned position of the arena and returns that position.
inline std::size_t Reserve(std::size_t& cursor, std::size_t bytes) {
	cursor = AlignUp(cursor);
	const std::size_t start = cursor;
	cursor += bytes;
	return start;
}


// Overflow chunk bytes one page holds for a row whose key has keyLength bytes. Zero when the page cannot hold the header.
inline std::size_t ChunkCapacity(const Config& config, std::size_t keyLength) {
	return BTree::OverflowChunkCapacity(config.segmentStore.pageSize - Storage::PageHeaderBytes, keyLength);
}


// Pages a value of valueLength bytes needs, for a row whose key has keyLength bytes.
inline std::size_t ChainPagesFor(const Config& config, std::size_t keyLength, std::size_t valueLength) {
	const std::size_t capacity = ChunkCapacity(config, keyLength);
	return capacity == 0 ? 0 : (valueLength + capacity - 1) / capacity;
}


inline std::optional<Layout> LayoutFor(const Config& config) {
	const std::size_t storeBytes = SegmentStore::RequiredArenaBytes(config.segmentStore);
	if (storeBytes == 0) {
		return std::nullopt;
	}
	const std::size_t pageBytes = config.segmentStore.pageSize;
	const std::size_t payloadBytes = pageBytes - Storage::PageHeaderBytes;
	const std::size_t frames = config.frameCount;
	const std::size_t keyBytes = config.maximumKeyBytes;
	const std::size_t valueBytes = config.maximumInlineValueBytes;
	const std::size_t largeValueBytes = config.maximumValueBytes;
	const std::size_t overflowPages = config.maximumOverflowPagesPerBatch;
	const std::size_t segments = config.maximumSegments;

	if (frames < MinimumFrameCount || keyBytes < CatalogKeyBytes) {
		return std::nullopt;
	}
	if (valueBytes < CatalogValueHeaderBytes + MaximumTreeNameBytes + ReferenceBytes) {
		return std::nullopt;
	}
	if (largeValueBytes < valueBytes || largeValueBytes > MaximumValueLimitBytes) {
		return std::nullopt;
	}
	// Two of the largest entries must fit one node, so that every split and every merge has a valid cut.
	const std::size_t largestEntry = BTree::EntryHeaderBytes + keyBytes + std::max(valueBytes, BTree::OverflowDescriptorBytes);
	if (payloadBytes < BTree::NodeHeaderBytes + 2 * largestEntry) {
		return std::nullopt;
	}
	// An overflow page holds its header and at least one byte of chunk.
	if (overflowPages > 0 && BTree::OverflowChunkCapacity(payloadBytes, keyBytes) == 0) {
		return std::nullopt;
	}
	// The largest value is written in one batch, so its whole chain must fit the batch's overflow pages.
	if (largeValueBytes > valueBytes) {
		const std::size_t chainPages = ChainPagesFor(config, keyBytes, largeValueBytes);
		if (chainPages == 0 || chainPages > overflowPages) {
			return std::nullopt;
		}
	}
	// The segment usage table is one page, and it holds an entry for every segment the store keeps.
	if (segments < config.reservedSegments + 2U || segments > Storage::UsageCapacity(payloadBytes)) {
		return std::nullopt;
	}
	// A user commit that deletes may use the first reserved segment, and the rest are kept for cleaning. Fewer than two reserved segments
	// leave cleaning no segment of its own, so the store could not empty a victim once the user commits have filled the table.
	if (config.reservedSegments < 2U || config.reservedSegments + 2U > segments || config.cleanThreshold > segments || config.cleanPagesPerCommit == 0) {
		return std::nullopt;
	}
	if (config.maximumSnapshots == 0) {
		return std::nullopt;
	}
	// A batch may hold every frame dirty, and its commit must then fit one segment together with its overflow pages, its usage page and its
	// record.
	const std::size_t slots = config.segmentStore.segmentSize / pageBytes - 1;
	const std::size_t commitPages = frames + overflowPages + 1;
	const std::size_t recordBytes = Storage::CommitRecordHeaderBytes
		+ Storage::CommitRecordChecksumEntryBytes * commitPages
		+ RootPayloadBytes;
	const std::size_t recordSlots = (recordBytes + pageBytes - 1) / pageBytes;
	if (slots < commitPages + recordSlots) {
		return std::nullopt;
	}

	Layout layout;
	layout.storeBytes = storeBytes;
	layout.framePayloadBytes = payloadBytes;
	layout.stagingBytes = 2 * payloadBytes + keyBytes + BTree::NodeHeaderBytes;

	std::size_t cursor = 0;
	layout.coreOffset = Reserve(cursor, sizeof(DatabaseCore));
	layout.storeOffset = Reserve(cursor, storeBytes);
	layout.frameStateOffset = Reserve(cursor, frames * sizeof(FrameState));
	layout.payloadOffset = Reserve(cursor, frames * payloadBytes);
	layout.stagingOffset = Reserve(cursor, layout.stagingBytes);
	layout.separatorOffset = Reserve(cursor, keyBytes);
	layout.lookupOffset = Reserve(cursor, valueBytes);
	layout.entryOffset = Reserve(cursor, valueBytes);
	layout.pageInputOffset = Reserve(cursor, commitPages * sizeof(PageInput));
	layout.overflowEntryOffset = Reserve(cursor, overflowPages * sizeof(BTree::OverflowEntry));
	layout.overflowWorkspaceOffset = Reserve(cursor, overflowPages * payloadBytes);
	layout.chainIndexOffset = Reserve(cursor, overflowPages * sizeof(BTree::OverflowIndex));
	layout.usageEntryOffset = Reserve(cursor, segments * sizeof(Storage::UsageEntry));
	layout.usageNextOffset = Reserve(cursor, (segments + 1) * sizeof(Storage::UsageEntry));
	layout.releaseOffset = Reserve(cursor, segments * sizeof(uint32));
	layout.usagePayloadOffset = Reserve(cursor, payloadBytes);
	layout.valueBufferOffset = Reserve(cursor, largeValueBytes);
	layout.cleaningKeyOffset = Reserve(cursor, keyBytes);
	layout.nameOffset = Reserve(cursor, MaximumTreeNameBytes);
	layout.snapshotOffset = Reserve(cursor, config.maximumSnapshots * sizeof(SnapshotMark));
	layout.totalBytes = AlignUp(cursor);
	return layout;
}


// Places the state of a database in the arena: the frame bookkeeping, the page inputs, the overflow table, the usage table and the core.
inline DatabaseCore* PlaceCore(std::span<uint8> arena, const Layout& layout, const Config& config, SegmentStore&& store) {
	const std::size_t frames = config.frameCount;
	const std::size_t overflowPages = config.maximumOverflowPagesPerBatch;
	const std::size_t payloadBytes = layout.framePayloadBytes;
	const std::size_t segments = config.maximumSegments;

	std::span<FrameState> frameStates(
		reinterpret_cast<FrameState*>(arena.data() + layout.frameStateOffset),
		frames);
	for (FrameState& state : frameStates) {
		std::construct_at(std::addressof(state));
	}
	std::span<PageInput> pageInputs(
		reinterpret_cast<PageInput*>(arena.data() + layout.pageInputOffset),
		frames + overflowPages + 1);
	for (PageInput& input : pageInputs) {
		std::construct_at(std::addressof(input));
	}
	std::span<BTree::OverflowEntry> overflowEntries(
		reinterpret_cast<BTree::OverflowEntry*>(arena.data() + layout.overflowEntryOffset),
		overflowPages);
	for (BTree::OverflowEntry& entry : overflowEntries) {
		std::construct_at(std::addressof(entry));
	}
	std::span<Storage::UsageEntry> usageEntries(
		reinterpret_cast<Storage::UsageEntry*>(arena.data() + layout.usageEntryOffset),
		segments);
	// The next table holds one entry more than the segments: a commit builds it before retirement drops the entries it no longer needs.
	std::span<Storage::UsageEntry> usageNext(
		reinterpret_cast<Storage::UsageEntry*>(arena.data() + layout.usageNextOffset),
		segments + 1);
	for (std::size_t index = 0; index < segments; index++) {
		std::construct_at(std::addressof(usageEntries[index]));
	}
	for (std::size_t index = 0; index < segments + 1; index++) {
		std::construct_at(std::addressof(usageNext[index]));
	}

	std::span<SnapshotMark> snapshotMarks(
		reinterpret_cast<SnapshotMark*>(arena.data() + layout.snapshotOffset),
		config.maximumSnapshots);
	for (SnapshotMark& mark : snapshotMarks) {
		std::construct_at(std::addressof(mark));
	}

	BTree::PageCache cache(
		frameStates,
		arena.subspan(layout.payloadOffset, frames * payloadBytes),
		payloadBytes);
	BTree::OverflowBatch overflows(
		overflowEntries,
		arena.subspan(layout.overflowWorkspaceOffset, overflowPages * payloadBytes),
		payloadBytes);
	BTree::ReleaseLedger ledger(std::span<uint32>(
		reinterpret_cast<uint32*>(arena.data() + layout.releaseOffset),
		segments));
	return std::construct_at(
		reinterpret_cast<DatabaseCore*>(arena.data() + layout.coreOffset),
		DatabaseCore {
			.config = config,
			.store = std::move(store),
			.cache = std::move(cache),
			.overflows = std::move(overflows),
			.ledger = std::move(ledger),
			.staging = arena.subspan(layout.stagingOffset, layout.stagingBytes),
			.separator = arena.subspan(layout.separatorOffset, config.maximumKeyBytes),
			.lookupValue = arena.subspan(layout.lookupOffset, config.maximumInlineValueBytes),
			.nameBuffer = arena.subspan(layout.nameOffset, MaximumTreeNameBytes),
			.entryValue = arena.subspan(layout.entryOffset, config.maximumInlineValueBytes),
			.pageInputs = pageInputs,
			.chainIndexes = std::span<BTree::OverflowIndex>(
				reinterpret_cast<BTree::OverflowIndex*>(arena.data() + layout.chainIndexOffset),
				overflowPages),
			.usageEntries = usageEntries,
			.usageNext = usageNext,
			.usagePayload = arena.subspan(layout.usagePayloadOffset, payloadBytes),
			.valueBuffer = arena.subspan(layout.valueBufferOffset, config.maximumValueBytes),
			.cleaningKey = arena.subspan(layout.cleaningKeyOffset, config.maximumKeyBytes),
			.snapshotMarks = snapshotMarks,
		});
}


inline bool CatalogRowIsCommitted(std::span<const uint8> key, std::span<const uint8> value);


// Starts the release ledger of a batch over the entries of the committed usage table.
inline void BeginLedger(DatabaseCore& core) {
	core.ledger.Begin(core.usageEntries.first(core.usageCount));
}


inline BTree::TreeContext ContextFor(DatabaseCore& core, uint32 objectId) {
	return BTree::TreeContext {
		.store = core.store,
		.cache = core.cache,
		.overflows = core.overflows,
		.ledger = core.ledger,
		.staging = core.staging,
		.separator = core.separator,
		.objectId = objectId,
		.nodeCapacity = core.config.segmentStore.pageSize - Storage::PageHeaderBytes,
		.maximumKeyBytes = core.config.maximumKeyBytes,
		.maximumInlineValueBytes = core.config.maximumInlineValueBytes,
		.maximumValueBytes = core.config.maximumValueBytes,
		.allowOverflow = objectId != CatalogObjectId,
		.leafValueIsValid = objectId == CatalogObjectId ? &CatalogRowIsCommitted : nullptr,
	};
}


inline std::array<uint8, CatalogKeyBytes> CatalogKeyOf(TreeId tree) {
	std::array<uint8, CatalogKeyBytes> key {};
	ByteConverter::Put<uint32, ByteOrder::big>(key, 0, tree);
	return key;
}


inline TreeId TreeIdOf(std::span<const uint8> key) {
	return ByteConverter::Get<uint32, ByteOrder::big>(key, 0);
}


inline std::span<const uint8> NameBytes(std::string_view name) {
	return std::span<const uint8>(reinterpret_cast<const uint8*>(name.data()), name.size());
}


// Catalog value: kind (1 byte), name length (1), name, root reference (12).
inline std::size_t EncodeCatalogEntry(
	std::span<uint8> value,
	TreeKind kind,
	std::span<const uint8> name,
	const PageReference& root)
{
	value[0] = static_cast<uint8>(kind);
	value[1] = static_cast<uint8>(name.size());
	std::ranges::copy(name, value.subspan(CatalogValueHeaderBytes).begin());
	BTree::WriteReference(value.subspan(CatalogValueHeaderBytes + name.size(), ReferenceBytes), root);
	return CatalogValueHeaderBytes + name.size() + ReferenceBytes;
}


inline std::optional<CatalogEntry> DecodeCatalogEntry(std::span<const uint8> value) {
	if (value.size() < CatalogValueHeaderBytes) {
		return std::nullopt;
	}
	const std::size_t nameLength = value[1];
	if (nameLength == 0 || nameLength > MaximumTreeNameBytes) {
		return std::nullopt;
	}
	if (value.size() != CatalogValueHeaderBytes + nameLength + ReferenceBytes) {
		return std::nullopt;
	}
	const auto kind = static_cast<TreeKind>(value[0]);
	if (kind != TreeKind::ordered) {
		return std::nullopt;
	}
	CatalogEntry entry;
	entry.kind = kind;
	entry.name = value.subspan(CatalogValueHeaderBytes, nameLength);
	entry.root = BTree::ReadReference(value.subspan(CatalogValueHeaderBytes + nameLength, ReferenceBytes));
	return entry;
}


// Address a pending reference of the batch takes once the commit assigns addresses. A reference below the frame count names a dirty frame,
// whose batch position gives its page slot after the first slot of the commit. A reference past it names an overflow entry, which has a
// position only while it is live. Anything else is corrupted, not an index to follow.
inline Result<PageReference> Resolved(DatabaseCore& core, PageAddress first, const PageReference& reference) {
	if (!reference.pending) {
		return reference;
	}
	const std::span<FrameState> frames = core.cache.Frames();
	PageReference resolved;
	if (reference.frame < frames.size()) {
		if (!frames[reference.frame].dirty) {
			return ResultStatus::dataCorrupted;
		}
		resolved.address = PageAddress {first.segmentSequence, first.slot + frames[reference.frame].batchPosition};
		return resolved;
	}
	const std::size_t index = reference.frame - frames.size();
	if (index >= core.overflows.Capacity() || !core.overflows.Entry(static_cast<BTree::OverflowIndex>(index)).live) {
		return ResultStatus::dataCorrupted;
	}
	const BTree::OverflowEntry& entry = core.overflows.Entry(static_cast<BTree::OverflowIndex>(index));
	resolved.address = PageAddress {first.segmentSequence, first.slot + entry.batchPosition};
	return resolved;
}


// Replaces the pending reference stored at offset with the address it resolves to.
inline ResultStatus RewriteReference(std::span<uint8> payload, std::size_t offset, DatabaseCore& core, PageAddress first)
{
	const std::span<uint8> value = payload.subspan(offset, ReferenceBytes);
	const PageReference reference = BTree::ReadReference(value);
	if (reference.pending) {
		Result<PageReference> resolved = Resolved(core, first, reference);
		if (!resolved) {
			return resolved.Error();
		}
		BTree::WriteReference(value, *resolved);
	}
	return ResultStatus::ok;
}


// Rewrites the pending references of a dirty page before it is written. Internal nodes hold child references in their values. A leaf of a
// tree that allows overflow holds the first page of each overflow chain in its descriptors. Catalog leaves hold the root of each tree in the
// value, after the name. Each catalog value must decode first: its name length is what locates the root.
inline ResultStatus ResolveNodeReferences(
	std::span<uint8> payload,
	const FrameState& state,
	DatabaseCore& core,
	PageAddress first)
{
	const std::span<const uint8> view = payload;
	const std::size_t count = BTree::NodeCount(view);
	std::size_t offset = BTree::NodeHeaderBytes;
	for (std::size_t index = 0; index < count; index++) {
		const BTree::EntryView entry = BTree::ReadEntry(view, offset);
		const std::size_t valueOffset = entry.offset + BTree::EntryHeaderBytes + entry.key.size();
		if (state.level > 0) {
			ResultStatus rewritten = RewriteReference(payload, valueOffset, core, first);
			if (rewritten != ResultStatus::ok) {
				return rewritten;
			}
		} else if (entry.overflow) {
			ResultStatus rewritten = RewriteReference(payload, valueOffset, core, first);
			if (rewritten != ResultStatus::ok) {
				return rewritten;
			}
		} else if (state.objectId == CatalogObjectId) {
			if (!DecodeCatalogEntry(entry.value)) {
				return ResultStatus::dataCorrupted;
			}
			const std::size_t nameLength = entry.value[1];
			ResultStatus rewritten = RewriteReference(
				payload,
				valueOffset + CatalogValueHeaderBytes + nameLength,
				core,
				first);
			if (rewritten != ResultStatus::ok) {
				return rewritten;
			}
		}
		offset += entry.length;
	}
	return ResultStatus::ok;
}


// A committed catalog row must have a tree-id key of its size, and a value that decodes to a committed root: a pending root names a frame
// of the batch that wrote it, which a committed page cannot do. Applied to committed catalog leaves when they are pinned, before any of
// their rows is read.
inline bool CatalogRowIsCommitted(std::span<const uint8> key, std::span<const uint8> value) {
	if (key.size() != CatalogKeyBytes) {
		return false;
	}
	const std::optional<CatalogEntry> entry = DecodeCatalogEntry(value);
	return entry && !entry->root.pending;
}


inline ResultStatus CheckWritable(const DatabaseCore& core) {
	if (!core.usable) {
		return ResultStatus::ioError;
	}
	if (!core.batchOpen) {
		return ResultStatus::invalidArgument;
	}
	return ResultStatus::ok;
}


// Checks that the next step fits the cache: dirtyFrames new dirty frames and pinnedFrames pinned ones, beside the dirty frames already
// held. A shortage returns outOfMemory before the step changes anything.
inline ResultStatus Admit(const DatabaseCore& core, std::size_t dirtyFrames, std::size_t pinnedFrames) {
	if (!core.cache.HasRoom(dirtyFrames, pinnedFrames)) {
		return ResultStatus::outOfMemory;
	}
	return ResultStatus::ok;
}


// A change to a tree and the catalog update that follows it. Each walks its tree once: a path copy of 2 frames per level plus one for a
// split at the root, and the same again for the catalog.
inline ResultStatus AdmitMutation(const DatabaseCore& core, std::size_t treeLevels, std::size_t catalogLevels) {
	const std::size_t dirty = 2 * (treeLevels + catalogLevels) + 2;
	const std::size_t pinned = std::max(treeLevels, catalogLevels) + 1;
	return Admit(core, dirty, pinned);
}


inline Result<CatalogEntry> LookUpEntryAt(DatabaseCore& core, const PageReference& catalogRoot, TreeId tree) {
	const std::array<uint8, CatalogKeyBytes> key = CatalogKeyOf(tree);
	Result<std::size_t> length = BTree::Lookup(ContextFor(core, CatalogObjectId), catalogRoot, key, core.lookupValue);
	if (!length) {
		return length.Error();
	}
	const std::optional<CatalogEntry> decoded = DecodeCatalogEntry(core.lookupValue.first(*length));
	if (!decoded) {
		return ResultStatus::dataCorrupted;
	}
	// The name is copied out of lookupValue: the next read into lookupValue overwrites it, and the caller may still store the entry.
	CatalogEntry entry = *decoded;
	std::ranges::copy(decoded->name, core.nameBuffer.begin());
	entry.name = core.nameBuffer.first(decoded->name.size());
	return entry;
}


// The entry as the batch sees it.
inline Result<CatalogEntry> LookUpEntry(DatabaseCore& core, TreeId tree) {
	return LookUpEntryAt(core, core.catalogRoot, tree);
}


// Stores the catalog entry of a tree with the given root. The name must not alias entryValue.
inline ResultStatus StoreCatalogEntry(
	DatabaseCore& core,
	TreeId tree,
	TreeKind kind,
	std::span<const uint8> name,
	const PageReference& root,
	bool replaceExisting)
{
	const std::size_t length = EncodeCatalogEntry(core.entryValue, kind, name, root);
	const std::array<uint8, CatalogKeyBytes> key = CatalogKeyOf(tree);
	Result<PageReference> newRoot = BTree::Insert(
		ContextFor(core, CatalogObjectId),
		core.catalogRoot,
		key,
		core.entryValue.first(length),
		replaceExisting);
	if (!newRoot) {
		return newRoot.Error();
	}
	core.catalogRoot = *newRoot;
	return ResultStatus::ok;
}


// The tree with the given name in the catalog at catalogRoot, if there is one.
inline Result<std::optional<TreeId>> FindTreeByNameAt(DatabaseCore& core, const PageReference& catalogRoot, std::string_view name) {
	std::array<uint8, CatalogKeyBytes> position {};
	std::span<const uint8> startKey {};
	bool strict = false;
	while (true) {
		Result<std::optional<BTree::RowLengths>> row = BTree::FindAtLeast(
			ContextFor(core, CatalogObjectId),
			catalogRoot,
			startKey,
			strict,
			core.separator,
			core.lookupValue);
		if (!row) {
			return row.Error();
		}
		if (!row->has_value()) {
			return std::optional<TreeId> {};
		}
		const BTree::RowLengths& lengths = **row;
		const std::optional<CatalogEntry> entry = DecodeCatalogEntry(core.lookupValue.first(lengths.valueLength));
		if (!entry) {
			return ResultStatus::dataCorrupted;
		}
		if (std::ranges::equal(entry->name, NameBytes(name))) {
			return std::optional<TreeId>(TreeIdOf(core.separator.first(lengths.keyLength)));
		}
		std::ranges::copy(core.separator.first(lengths.keyLength), position.begin());
		startKey = position;
		strict = true;
	}
}


// The tree with the given name in the batch's catalog, if there is one.
inline Result<std::optional<TreeId>> FindTreeByName(DatabaseCore& core, std::string_view name) {
	return FindTreeByNameAt(core, core.catalogRoot, name);
}


// Copies the bytes of an overflow value into the chain's pages of the batch, which the chain's entries already name. Each page holds its owner
// key, a placeholder next reference that the commit writes, its chunk length and the chunk. The entries are linked in chain order.
inline void WriteChain(
	DatabaseCore& core,
	TreeId tree,
	std::span<const uint8> key,
	std::span<const uint8> value,
	std::span<const BTree::OverflowIndex> chain)
{
	const std::size_t capacity = ChunkCapacity(core.config, key.size());
	std::size_t offset = 0;
	for (const BTree::OverflowIndex index : chain) {
		std::span<uint8> payload = core.overflows.Payload(index);
		BTree::OverflowEntry& entry = core.overflows.Entry(index);
		const std::size_t chunk = std::min(capacity, value.size() - offset);
		entry.objectId = tree;
		entry.chunkLength = static_cast<uint32>(chunk);
		ByteConverter::Put<uint16, ByteOrder::little>(payload, 0, static_cast<uint16>(key.size()));
		std::ranges::copy(key, payload.subspan(BTree::OverflowKeyLengthBytes).begin());
		std::ranges::fill(payload.subspan(BTree::OverflowNextOffset(key.size()), ReferenceBytes), uint8 {0});
		ByteConverter::Put<uint32, ByteOrder::little>(payload, BTree::OverflowChunkLengthOffset(key.size()), static_cast<uint32>(chunk));
		std::ranges::copy(value.subspan(offset, chunk), payload.subspan(BTree::OverflowChunkOffset(key.size())).begin());
		offset += chunk;
	}
}


// Adds (or, when replaceExisting, sets) a row, and points the catalog at the tree's new root when the root changed. A value above the inline
// limit is written to a chain of overflow pages first, and the leaf holds its descriptor.
inline ResultStatus WriteRow(
	DatabaseCore& core,
	TreeId tree,
	std::span<const uint8> key,
	std::span<const uint8> value,
	bool replaceExisting)
{
	ResultStatus writable = CheckWritable(core);
	if (writable != ResultStatus::ok) {
		return writable;
	}
	if (key.size() > core.config.maximumKeyBytes || value.size() > core.config.maximumValueBytes) {
		return ResultStatus::invalidArgument;
	}
	const bool overflow = value.size() > core.config.maximumInlineValueBytes;
	const std::size_t chainPages = overflow ? ChainPagesFor(core.config, key.size(), value.size()) : 0;
	if (overflow && chainPages == 0) {
		return ResultStatus::invalidArgument;
	}
	if (chainPages > core.overflows.Capacity()) {
		// No batch can hold a value that needs more overflow pages than the table has.
		return ResultStatus::invalidArgument;
	}
	Result<CatalogEntry> entry = LookUpEntry(core, tree);
	if (!entry) {
		return entry.Error();
	}
	Result<std::size_t> treeLevels = BTree::LevelCount(ContextFor(core, tree), entry->root);
	if (!treeLevels) {
		return treeLevels.Error();
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	ResultStatus admitted = AdmitMutation(core, *treeLevels, *catalogLevels);
	if (admitted != ResultStatus::ok) {
		return admitted;
	}

	std::array<uint8, BTree::OverflowDescriptorBytes> stored {};
	Result<std::optional<BTree::StoredValue>> old = BTree::LookupStored(
		ContextFor(core, tree),
		entry->root,
		key,
		core.lookupValue,
		stored);
	if (!old) {
		return old.Error();
	}
	if (old->has_value() && !replaceExisting) {
		return ResultStatus::duplicateKey;
	}

	std::array<uint8, BTree::OverflowDescriptorBytes> descriptor {};
	if (overflow) {
		if (!core.overflows.Allocate(chainPages, core.chainIndexes.first(chainPages))) {
			return ResultStatus::outOfMemory;
		}
		WriteChain(core, tree, key, value, core.chainIndexes.first(chainPages));
		BTree::WriteOverflowDescriptor(
			descriptor,
			BTree::Detail::PendingOverflow(ContextFor(core, tree), core.chainIndexes[0]),
			value.size());
	}
	if (old->has_value() && old->value().overflow) {
		ResultStatus released = BTree::ReleaseOverflowChain(ContextFor(core, tree), stored, key);
		if (released != ResultStatus::ok) {
			return released;
		}
	}

	const std::span<const uint8> newValue = overflow
		? std::span<const uint8>(descriptor)
		: value;
	Result<PageReference> newRoot = BTree::Insert(
		ContextFor(core, tree),
		entry->root,
		key,
		newValue,
		replaceExisting,
		overflow);
	if (!newRoot) {
		return newRoot.Error();
	}
	if (*newRoot == entry->root) {
		return ResultStatus::ok;
	}
	return StoreCatalogEntry(core, tree, entry->kind, entry->name, *newRoot, true);
}


// Removes a row and reports whether it existed. The chain of an overflow value is released first.
inline Result<bool> RemoveRow(DatabaseCore& core, TreeId tree, std::span<const uint8> key) {
	ResultStatus writable = CheckWritable(core);
	if (writable != ResultStatus::ok) {
		return writable;
	}
	if (key.size() > core.config.maximumKeyBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<CatalogEntry> entry = LookUpEntry(core, tree);
	if (!entry) {
		return entry.Error();
	}
	Result<std::size_t> treeLevels = BTree::LevelCount(ContextFor(core, tree), entry->root);
	if (!treeLevels) {
		return treeLevels.Error();
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	ResultStatus admitted = AdmitMutation(core, *treeLevels, *catalogLevels);
	if (admitted != ResultStatus::ok) {
		return admitted;
	}

	std::array<uint8, BTree::OverflowDescriptorBytes> stored {};
	Result<std::optional<BTree::StoredValue>> old = BTree::LookupStored(
		ContextFor(core, tree),
		entry->root,
		key,
		core.lookupValue,
		stored);
	if (!old) {
		return old.Error();
	}
	if (!old->has_value()) {
		return false;
	}
	if (old->value().overflow) {
		ResultStatus released = BTree::ReleaseOverflowChain(ContextFor(core, tree), stored, key);
		if (released != ResultStatus::ok) {
			return released;
		}
	}

	Result<BTree::RemoveOutcome> outcome = BTree::Remove(ContextFor(core, tree), entry->root, key);
	if (!outcome) {
		return outcome.Error();
	}
	if (!outcome->removed) {
		return false;
	}
	if (!(outcome->root == entry->root)) {
		ResultStatus stored = StoreCatalogEntry(core, tree, entry->kind, entry->name, outcome->root, true);
		if (stored != ResultStatus::ok) {
			return stored;
		}
	}
	return true;
}


inline Result<TreeId> CreateTreeIn(DatabaseCore& core, std::string_view name, TreeKind kind) {
	ResultStatus writable = CheckWritable(core);
	if (writable != ResultStatus::ok) {
		return writable;
	}
	if (name.empty() || name.size() > MaximumTreeNameBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<std::optional<TreeId>> existing = FindTreeByName(core, name);
	if (!existing) {
		return existing.Error();
	}
	if (existing->has_value()) {
		// A tree of this name is already in the catalog: the name is not unique.
		return ResultStatus::nameNotUnique;
	}
	Result<std::size_t> catalogLevels = BTree::LevelCount(ContextFor(core, CatalogObjectId), core.catalogRoot);
	if (!catalogLevels) {
		return catalogLevels.Error();
	}
	// The new leaf is one dirty frame; the catalog insert is a path of the catalog.
	ResultStatus admitted = Admit(core, 2 * *catalogLevels + 2, *catalogLevels + 1);
	if (admitted != ResultStatus::ok) {
		return admitted;
	}

	const TreeId tree = core.nextTreeId;
	Result<PageReference> leaf = BTree::CreateEmptyTree(ContextFor(core, tree));
	if (!leaf) {
		return leaf.Error();
	}
	ResultStatus stored = StoreCatalogEntry(core, tree, kind, NameBytes(name), *leaf, false);
	if (stored != ResultStatus::ok) {
		return stored;
	}
	core.nextTreeId = tree + 1;
	return tree;
}


// Looks a key up in a tree of the catalog at catalogRoot. The usability and key checks are the caller's.
inline Result<std::size_t> FindValueAt(
	DatabaseCore& core,
	const PageReference& catalogRoot,
	TreeId tree,
	std::span<const uint8> key,
	std::span<uint8> valueOut)
{
	Result<CatalogEntry> entry = LookUpEntryAt(core, catalogRoot, tree);
	if (!entry) {
		return entry.Error();
	}
	return BTree::Lookup(ContextFor(core, tree), entry->root, key, valueOut);
}


// Discards every dirty frame and returns the catalog, the tree-id counter and the overflow table to the committed state. The releases the
// batch counted are dropped with it.
inline void AbortBatch(DatabaseCore& core) {
	std::span<FrameState> frames = core.cache.Frames();
	for (std::size_t index = 0; index < frames.size(); index++) {
		if (frames[index].dirty) {
			core.cache.Discard(static_cast<BTree::FrameIndex>(index));
		}
	}
	core.overflows.Clear();
	core.catalogRoot = core.committedCatalogRoot;
	core.nextTreeId = core.committedNextTreeId;
	core.batchOpen = false;
	BeginLedger(core);
}


}  // namespace EBDB::Detail
