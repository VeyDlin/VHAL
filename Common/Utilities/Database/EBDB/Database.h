#pragma once
#include <Utilities/Database/EBDB/BTree/Tree.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/Commit.h>
#include <Utilities/Database/EBDB/Core.h>
#include <Utilities/Database/EBDB/Operations.h>
#include <Utilities/Database/EBDB/Storage/SegmentStore.h>
#include <Utilities/Database/EBDB/Storage/SegmentTypes.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>


// An embedded database for microcontrollers: ordered trees of byte keys and values, in one arena, on a file system that honours the
// contract of IFileSystem (data appended and synced is durable). A batch is written with Begin, Insert, Update, Delete and Commit; a
// Snapshot reads the last commit and keeps reading it while later commits land. Every failure is a ResultStatus, and nothing allocates
// after Create or Open.
//
// The on-disk format is in the wiki page Format.md beside this header. The arena sizes are given by Database::RequiredArenaBytes.


namespace EBDB {


class Database;

using BTree::PageReference;
using BTree::ReferenceBytes;


// Length of the key and the value of one row that a cursor returned. The bytes are in the buffers the caller gave.
struct CursorRow {
	std::size_t keyLength = 0;
	std::size_t valueLength = 0;
};


// Forward scan over the rows of one tree, from a start key up to an optional end key (exclusive). The cursor keeps its position as a key,
// not as a page, so the batch may write to the tree between calls: each call reads the tree as it is then. The workspace given to
// OpenCursor holds the position and the end key, so the cursor needs no memory of its own.
class Cursor {
private:
	Database* database = nullptr;
	TreeId tree = 0;
	std::span<uint8> positionKey {};
	std::span<uint8> endKey {};
	std::size_t positionLength = 0;
	std::size_t endLength = 0;
	bool hasEnd = false;
	bool started = false;
	bool finished = false;


public:
	// Copies the next row into keyOut and valueOut. An empty result means the scan has no more rows. A buffer that is too small fails with
	// invalidArgument.
	inline Result<std::optional<CursorRow>> Next(std::span<uint8> keyOut, std::span<uint8> valueOut);

	friend class Database;
};


// A read-only view of the database as the last commit left it. It keeps reading the same rows after later commits, because a commit never
// rewrites a page that an earlier commit wrote. Its lookups do not wait for a batch. An open snapshot keeps only the segments it reaches, so
// the pages it reads stay in the store while other segments are reclaimed. A snapshot is move-only and closes when it is destroyed.
class Snapshot {
private:
	Core* core = nullptr;
	PageReference catalogRoot {};
	std::size_t markIndex = 0;


	inline Snapshot(Core* coreObject, std::size_t index, const PageReference& root);

	inline void Close();


public:
	inline Snapshot(const Snapshot& other) = delete;
	inline Snapshot& operator=(const Snapshot& other) = delete;
	inline Snapshot(Snapshot&& other) noexcept;
	inline Snapshot& operator=(Snapshot&& other) noexcept;
	inline ~Snapshot();

	inline Result<TreeId> FindTree(std::string_view name);

	// Copies the value of a key into valueOut and returns its length. notFound when the key is absent.
	inline Result<std::size_t> Find(TreeId tree, std::span<const uint8> key, std::span<uint8> valueOut);

	friend class Database;
};


// A database in an arena. Writes happen in one batch at a time: Begin opens it, Commit publishes every change of the batch in one commit
// record, and Abort discards them. Reads see the batch's own changes while it is open. The database never allocates;
// Database::RequiredArenaBytes gives the arena it needs.
class Database {
private:
	Core* core = nullptr;


	inline explicit Database(Core* coreObject);

	static inline Result<std::optional<CursorRow>> NextRow(Cursor& cursor, std::span<uint8> keyOut, std::span<uint8> valueOut);


public:
	// Arena bytes a configuration needs. Zero when the configuration is not valid.
	static inline std::size_t RequiredArenaBytes(const Config& config);

	// Creates an empty database in the directory, identified by storeIdentity.
	static inline Result<Database> Create(
		IFileSystem& fileSystem,
		std::string_view directory,
		const Config& config,
		uint64 storeIdentity,
		std::span<uint8> arena);

	// Opens a database and recovers its last commit.
	static inline Result<Database> Open(
		IFileSystem& fileSystem,
		std::string_view directory,
		const Config& config,
		std::span<uint8> arena);

	// Bytes of workspace that OpenCursor needs.
	inline std::size_t CursorWorkspaceBytes() const;

	// The longest key and the longest value that the configuration allows (Config::maximumKeyBytes and Config::maximumValueBytes). A store
	// checks its keys and values against them before it writes.
	inline std::size_t MaximumKeyBytes() const;
	inline std::size_t MaximumValueBytes() const;

	// A snapshot of the last commit. Fails with ioError after a failed commit.
	inline Result<Snapshot> OpenSnapshot();

	// Opens a batch. Fails with tooManyTransactions while another batch is open.
	inline ResultStatus Begin();

	inline bool InBatch() const;

	// Publishes the batch in one commit record. Fails with transactionTooLarge, leaving the batch open, when the batch cannot be committed in one
	// segment; the caller then aborts it.
	inline Result<CommitReceipt> Commit();

	// Discards the batch.
	inline ResultStatus Abort();

	// Creates an empty tree with this name. Needs an open batch. A tree of the same name fails with nameNotUnique.
	inline Result<TreeId> CreateTree(std::string_view name, TreeKind kind);

	// Finds a tree by name in the database as the batch sees it.
	inline Result<TreeId> FindTree(std::string_view name);

	// Adds a row. Needs an open batch. A key that exists fails with duplicateKey.
	inline ResultStatus Insert(TreeId tree, std::span<const uint8> key, std::span<const uint8> value);

	// Sets the value of a key, adding the row when the key is absent. Needs an open batch.
	inline ResultStatus Update(TreeId tree, std::span<const uint8> key, std::span<const uint8> value);

	// Removes a row and reports whether it existed. Needs an open batch.
	inline Result<bool> Delete(TreeId tree, std::span<const uint8> key);

	// Copies the value of a key into valueOut and returns its length. notFound when the key is absent.
	inline Result<std::size_t> Find(TreeId tree, std::span<const uint8> key, std::span<uint8> valueOut);

	// A cursor over the rows from startKey up to endKey (exclusive, when given). workspace must hold CursorWorkspaceBytes() bytes and must
	// outlive the cursor.
	inline Result<Cursor> OpenCursor(
		TreeId tree,
		std::span<const uint8> startKey,
		std::optional<std::span<const uint8>> endKey,
		std::span<uint8> workspace);

	// Discards an open batch and closes the segment store. The database cannot be used afterwards.
	inline ResultStatus Close();

	friend class Cursor;
	// Test access to the core: the usage table, the cleaner and the store of an open database. Defined by the database tests only.
	friend struct DatabaseTestAccess;
};


inline Database::Database(Core* coreObject) :
	core(coreObject)
{
}


inline std::size_t Database::RequiredArenaBytes(const Config& config) {
	const std::optional<Detail::Layout> layout = Detail::LayoutFor(config);
	return layout ? layout->totalBytes : 0;
}


inline Result<Database> Database::Create(
	IFileSystem& fileSystem,
	std::string_view directory,
	const Config& config,
	uint64 storeIdentity,
	std::span<uint8> arena)
{
	const std::optional<Detail::Layout> layout = Detail::LayoutFor(config);
	if (!layout) {
		return ResultStatus::invalidArgument;
	}
	if (reinterpret_cast<std::uintptr_t>(arena.data()) % Detail::ArenaAlignment != 0) {
		return ResultStatus::invalidArgument;
	}
	if (arena.size() < layout->totalBytes) {
		return ResultStatus::outOfMemory;
	}

	Result<SegmentStore> store = SegmentStore::Create(
		fileSystem,
		directory,
		config.segmentStore,
		storeIdentity,
		arena.subspan(layout->storeOffset, layout->storeBytes));
	if (!store) {
		return store.Error();
	}
	Core* core = Detail::PlaceCore(arena, *layout, config, std::move(*store));

	// The first commit publishes the empty catalog, so that every open finds a catalog root.
	core->batchOpen = true;
	Detail::BeginLedger(*core);
	Result<PageReference> catalogRoot = BTree::CreateEmptyTree(Detail::ContextFor(*core, Detail::CatalogObjectId));
	if (!catalogRoot) {
		return catalogRoot.Error();
	}
	core->catalogRoot = *catalogRoot;
	Detail::CleaningOutcome cleaning;
	Result<CommitReceipt> committed = Detail::CommitBatch(*core, Detail::CommitKind::user, cleaning);
	if (!committed) {
		return committed.Error();
	}
	return Database(core);
}


inline Result<Database> Database::Open(
	IFileSystem& fileSystem,
	std::string_view directory,
	const Config& config,
	std::span<uint8> arena)
{
	const std::optional<Detail::Layout> layout = Detail::LayoutFor(config);
	if (!layout) {
		return ResultStatus::invalidArgument;
	}
	if (reinterpret_cast<std::uintptr_t>(arena.data()) % Detail::ArenaAlignment != 0) {
		return ResultStatus::invalidArgument;
	}
	if (arena.size() < layout->totalBytes) {
		return ResultStatus::outOfMemory;
	}

	Result<SegmentStore> store = SegmentStore::Open(
		fileSystem,
		directory,
		config.segmentStore,
		arena.subspan(layout->storeOffset, layout->storeBytes));
	if (!store) {
		return store.Error();
	}
	const std::span<const uint8> rootPayload = store->RootPayload();
	if (rootPayload.size() != Detail::RootPayloadBytes) {
		return ResultStatus::dataCorrupted;
	}
	const PageReference catalogRoot = BTree::ReadReference(rootPayload.first(ReferenceBytes));
	const PageReference usageRoot = BTree::ReadReference(rootPayload.subspan(Detail::RootUsageRootOffset, ReferenceBytes));
	const TreeId nextTreeId = ByteConverter::Get<uint32, ByteOrder::little>(rootPayload, Detail::RootNextTreeIdOffset);
	if (catalogRoot.pending || nextTreeId == 0) {
		return ResultStatus::dataCorrupted;
	}

	Core* core = Detail::PlaceCore(arena, *layout, config, std::move(*store));
	// The usage table is read from the store before anything else is changed, so a damaged table fails the open.
	ResultStatus restored = Detail::RestoreUsage(*core, usageRoot);
	if (restored != ResultStatus::ok) {
		return restored;
	}
	// The files a cut left behind are removed before the database is used. A removal that fails fails the open.
	ResultStatus swept = Detail::SweepSegments(*core);
	if (swept != ResultStatus::ok) {
		return swept;
	}
	core->oldestFile = Detail::OldestFileOf(core->usageEntries.first(core->usageCount), core->store.CurrentSegmentSequence());
	core->committedCatalogRoot = catalogRoot;
	core->catalogRoot = catalogRoot;
	core->committedNextTreeId = nextTreeId;
	core->nextTreeId = nextTreeId;
	return Database(core);
}


inline std::size_t Database::CursorWorkspaceBytes() const {
	return 2 * core->config.maximumKeyBytes;
}


inline std::size_t Database::MaximumKeyBytes() const {
	return core->config.maximumKeyBytes;
}


inline std::size_t Database::MaximumValueBytes() const {
	return core->config.maximumValueBytes;
}


inline ResultStatus Database::Begin() {
	if (!core->usable) {
		return ResultStatus::ioError;
	}
	if (core->batchOpen) {
		return ResultStatus::tooManyTransactions;
	}
	// Under pressure the store empties its cleaning victim first, in commits of their own, so that the batch opens with every frame free.
	const ResultStatus cleaned = Detail::CleanBeforeBatch(*core);
	if (cleaned != ResultStatus::ok) {
		return cleaned;
	}
	core->batchOpen = true;
	Detail::BeginLedger(*core);
	return ResultStatus::ok;
}


inline bool Database::InBatch() const {
	return core->batchOpen;
}


inline Result<CommitReceipt> Database::Commit() {
	if (!core->batchOpen) {
		return ResultStatus::invalidArgument;
	}
	Detail::CleaningOutcome cleaning;
	return Detail::CommitBatch(*core, Detail::CommitKind::user, cleaning);
}


inline ResultStatus Database::Abort() {
	if (!core->batchOpen) {
		return ResultStatus::invalidArgument;
	}
	Detail::AbortBatch(*core);
	return ResultStatus::ok;
}


inline Result<TreeId> Database::CreateTree(std::string_view name, TreeKind kind) {
	return Detail::CreateTreeIn(*core, name, kind);
}


inline Result<TreeId> Database::FindTree(std::string_view name) {
	if (!core->usable) {
		return ResultStatus::ioError;
	}
	Result<std::optional<TreeId>> found = Detail::FindTreeByName(*core, name);
	if (!found) {
		return found.Error();
	}
	if (!found->has_value()) {
		return ResultStatus::notFound;
	}
	return **found;
}


inline ResultStatus Database::Insert(TreeId tree, std::span<const uint8> key, std::span<const uint8> value) {
	return Detail::WriteRow(*core, tree, key, value, false);
}


inline ResultStatus Database::Update(TreeId tree, std::span<const uint8> key, std::span<const uint8> value) {
	return Detail::WriteRow(*core, tree, key, value, true);
}


inline Result<bool> Database::Delete(TreeId tree, std::span<const uint8> key) {
	return Detail::RemoveRow(*core, tree, key);
}


inline Result<std::size_t> Database::Find(TreeId tree, std::span<const uint8> key, std::span<uint8> valueOut) {
	if (!core->usable) {
		return ResultStatus::ioError;
	}
	if (key.size() > core->config.maximumKeyBytes) {
		return ResultStatus::invalidArgument;
	}
	return Detail::FindValueAt(*core, core->catalogRoot, tree, key, valueOut);
}


// A snapshot reads the last committed catalog. It is opened at that commit, while the commit's segment is the current one, and that pair
// bounds what it reaches (see SnapshotMark). Fails with tooManyTransactions when every mark is taken.
inline Result<Snapshot> Database::OpenSnapshot() {
	if (!core->usable) {
		return ResultStatus::ioError;
	}
	for (std::size_t index = 0; index < core->snapshotMarks.size(); index++) {
		SnapshotMark& mark = core->snapshotMarks[index];
		if (!mark.open) {
			mark.open = true;
			mark.commitSequence = core->store.LastCommitSequence();
			mark.segmentSequence = core->store.CurrentSegmentSequence();
			return Snapshot(core, index, core->committedCatalogRoot);
		}
	}
	return ResultStatus::tooManyTransactions;
}


inline Snapshot::Snapshot(Core* coreObject, std::size_t index, const PageReference& root) :
	core(coreObject),
	catalogRoot(root),
	markIndex(index)
{
}


inline Snapshot::Snapshot(Snapshot&& other) noexcept :
	core(other.core),
	catalogRoot(other.catalogRoot),
	markIndex(other.markIndex)
{
	other.core = nullptr;
}


inline Snapshot& Snapshot::operator=(Snapshot&& other) noexcept {
	if (this != &other) {
		Close();
		core = other.core;
		catalogRoot = other.catalogRoot;
		markIndex = other.markIndex;
		other.core = nullptr;
	}
	return *this;
}


inline Snapshot::~Snapshot() {
	Close();
}


inline void Snapshot::Close() {
	if (core != nullptr) {
		core->snapshotMarks[markIndex].open = false;
		core = nullptr;
	}
}


inline Result<TreeId> Snapshot::FindTree(std::string_view name) {
	if (core == nullptr || !core->usable) {
		return ResultStatus::ioError;
	}
	Result<std::optional<TreeId>> found = Detail::FindTreeByNameAt(*core, catalogRoot, name);
	if (!found) {
		return found.Error();
	}
	if (!found->has_value()) {
		return ResultStatus::notFound;
	}
	return **found;
}


inline Result<std::size_t> Snapshot::Find(TreeId tree, std::span<const uint8> key, std::span<uint8> valueOut) {
	if (core == nullptr || !core->usable) {
		return ResultStatus::ioError;
	}
	if (key.size() > core->config.maximumKeyBytes) {
		return ResultStatus::invalidArgument;
	}
	return Detail::FindValueAt(*core, catalogRoot, tree, key, valueOut);
}


inline Result<Cursor> Database::OpenCursor(
	TreeId tree,
	std::span<const uint8> startKey,
	std::optional<std::span<const uint8>> endKey,
	std::span<uint8> workspace)
{
	if (!core->usable) {
		return ResultStatus::ioError;
	}
	const std::size_t keyBytes = core->config.maximumKeyBytes;
	if (startKey.size() > keyBytes || (endKey && endKey->size() > keyBytes)) {
		return ResultStatus::invalidArgument;
	}
	if (workspace.size() < 2 * keyBytes) {
		return ResultStatus::invalidArgument;
	}
	Result<Detail::CatalogEntry> entry = Detail::LookUpEntry(*core, tree);
	if (!entry) {
		return entry.Error();
	}

	Cursor cursor;
	cursor.database = this;
	cursor.tree = tree;
	cursor.positionKey = workspace.first(keyBytes);
	std::ranges::copy(startKey, cursor.positionKey.begin());
	cursor.positionLength = startKey.size();
	cursor.endKey = workspace.subspan(keyBytes, keyBytes);
	if (endKey) {
		std::ranges::copy(*endKey, cursor.endKey.begin());
		cursor.endLength = endKey->size();
		cursor.hasEnd = true;
	}
	return cursor;
}


inline ResultStatus Database::Close() {
	if (core->batchOpen) {
		Detail::AbortBatch(*core);
	}
	core->usable = false;
	return core->store.Close();
}


inline Result<std::optional<CursorRow>> Cursor::Next(std::span<uint8> keyOut, std::span<uint8> valueOut) {
	return Database::NextRow(*this, keyOut, valueOut);
}


inline Result<std::optional<CursorRow>> Database::NextRow(
	Cursor& cursor,
	std::span<uint8> keyOut,
	std::span<uint8> valueOut)
{
	Core& state = *cursor.database->core;
	if (cursor.finished) {
		return std::optional<CursorRow> {};
	}
	if (!state.usable) {
		return ResultStatus::ioError;
	}
	Result<Detail::CatalogEntry> entry = Detail::LookUpEntry(state, cursor.tree);
	if (!entry) {
		return entry.Error();
	}
	Result<std::optional<BTree::RowLengths>> row = BTree::FindAtLeast(
		Detail::ContextFor(state, cursor.tree),
		entry->root,
		cursor.positionKey.first(cursor.positionLength),
		cursor.started,
		keyOut,
		valueOut);
	if (!row) {
		return row.Error();
	}
	if (!row->has_value()) {
		cursor.finished = true;
		return std::optional<CursorRow> {};
	}

	const BTree::RowLengths lengths = **row;
	const std::span<const uint8> key = std::span<const uint8>(keyOut).first(lengths.keyLength);
	const std::span<const uint8> end = std::span<const uint8>(cursor.endKey).first(cursor.endLength);
	if (cursor.hasEnd && !std::ranges::lexicographical_compare(key, end)) {
		cursor.finished = true;
		return std::optional<CursorRow> {};
	}
	std::ranges::copy(key, cursor.positionKey.begin());
	cursor.positionLength = key.size();
	cursor.started = true;

	CursorRow rowOut;
	rowOut.keyLength = lengths.keyLength;
	rowOut.valueLength = lengths.valueLength;
	return std::optional<CursorRow>(rowOut);
}


}  // namespace EBDB
