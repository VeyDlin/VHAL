#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "DatabaseSupport.h"
#include "DatabaseTest.h"
#include "FaultInjectingFileSystem.h"


// B-tree and database checks against a fault-free file system: named trees and their survival across reopen, row operations, splits and
// merges with the first and last keys, a range scan across leaves, a drain of every row, a snapshot that outlives later commits, a
// frame shortage inside a batch, refused arguments, and batches that commit several trees together or not at all.


namespace {


using EBDB::Config;
using EBDB::Database;
using EBDB::TreeId;
using EBDB::TreeKind;
using EBDB::Test::Bytes;
using EBDB::Test::FaultInjectingFileSystem;
using EBDB::Test::ReadAllRows;
using EBDB::Test::RowMap;
using EBDB::Test::SmallDatabaseConfig;


constexpr uint64 TestIdentity = 0xDB0000000001ULL;


// A key of exactly the configured key length, so that all keys have equal length.
std::string Padded(std::size_t value, std::size_t width) {
	std::string digits = std::to_string(value);
	return std::string(width - digits.size(), '0') + digits;
}


// Creates a database in an arena that the caller keeps alive for as long as the database is used.
Result<Database> CreateIn(IFileSystem& fileSystem, const Config& config, std::vector<uint8>& arena) {
	arena.assign(Database::RequiredArenaBytes(config), uint8 {0});
	return Database::Create(fileSystem, "", config, TestIdentity, arena);
}


Result<Database> OpenIn(IFileSystem& fileSystem, const Config& config, std::vector<uint8>& arena) {
	arena.assign(Database::RequiredArenaBytes(config), uint8 {0});
	return Database::Open(fileSystem, "", config, arena);
}


// The id of a tree that was just created, or zero when the creation failed; the checks around it then fail.
TreeId TreeOrZero(Result<TreeId> created) {
	return created.IsOk() ? created.Value() : 0U;
}


// Writes rows [from, to) one commit each, with the value "v" followed by the index.
void InsertRowsCommitEach(Database& database, std::size_t from, std::size_t to, TreeId tree, std::size_t width, RowMap& model) {
	for (std::size_t index = from; index < to; index++) {
		const std::string key = Padded(index, width);
		const std::string value = "v" + std::to_string(index);
		EBDB_CHECK(database.Begin() == ResultStatus::ok);
		EBDB_CHECK(database.Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		EBDB_CHECK(database.Commit().IsOk());
		model[key] = value;
	}
}


}  // namespace


EBDB_TEST(DatabaseCreatesNamedTreesThatSurviveReopen) {
	FaultInjectingFileSystem fileSystem(3);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	Result<TreeId> orders = created->CreateTree("orders", TreeKind::ordered);
	Result<TreeId> users = created->CreateTree("users", TreeKind::ordered);
	EBDB_CHECK(orders.IsOk() && users.IsOk());
	if (!orders.IsOk() || !users.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Insert(*orders, Bytes("a"), Bytes("1")) == ResultStatus::ok);
	EBDB_CHECK(created->Commit().IsOk());
	EBDB_CHECK(created->Close() == ResultStatus::ok);

	std::vector<uint8> reopenedArena;
	Result<Database> reopened = OpenIn(fileSystem, config, reopenedArena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	Result<TreeId> foundOrders = reopened->FindTree("orders");
	EBDB_CHECK(foundOrders.IsOk() && *foundOrders == *orders);
	Result<TreeId> foundUsers = reopened->FindTree("users");
	EBDB_CHECK(foundUsers.IsOk() && *foundUsers == *users);
	Result<TreeId> missing = reopened->FindTree("missing");
	EBDB_CHECK(!missing.IsOk() && missing.Error() == ResultStatus::notFound);

	std::vector<uint8> value(8);
	Result<std::size_t> length = reopened->Find(*orders, Bytes("a"), value);
	EBDB_CHECK(length.IsOk() && *length == 1 && value[0] == uint8 {'1'});

	// A name is unique, and a new tree gets an id that was never used.
	EBDB_CHECK(reopened->Begin() == ResultStatus::ok);
	Result<TreeId> duplicate = reopened->CreateTree("orders", TreeKind::ordered);
	EBDB_CHECK(!duplicate.IsOk() && duplicate.Error() == ResultStatus::nameNotUnique);
	Result<TreeId> fresh = reopened->CreateTree("carts", TreeKind::ordered);
	EBDB_CHECK(fresh.IsOk() && *fresh > *users);
	EBDB_CHECK(reopened->Commit().IsOk());
}


EBDB_TEST(InsertFindUpdateAndDeleteOneRow) {
	FaultInjectingFileSystem fileSystem(4);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("t", TreeKind::ordered));
	EBDB_CHECK(tree != 0);
	EBDB_CHECK(created->Commit().IsOk());

	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Insert(tree, Bytes("k1"), Bytes("v1")) == ResultStatus::ok);
	const ResultStatus duplicate = created->Insert(tree, Bytes("k1"), Bytes("again"));
	EBDB_CHECK(duplicate == ResultStatus::duplicateKey);

	std::vector<uint8> value(32);
	EBDB_CHECK(created->Update(tree, Bytes("k1"), Bytes("v2")) == ResultStatus::ok);
	Result<std::size_t> length = created->Find(tree, Bytes("k1"), value);
	EBDB_CHECK(length.IsOk() && *length == 2 && value[1] == uint8 {'2'});

	Result<bool> removed = created->Delete(tree, Bytes("k1"));
	EBDB_CHECK(removed.IsOk() && *removed);
	Result<bool> removedAgain = created->Delete(tree, Bytes("k1"));
	EBDB_CHECK(removedAgain.IsOk() && !*removedAgain);
	Result<std::size_t> gone = created->Find(tree, Bytes("k1"), value);
	EBDB_CHECK(!gone.IsOk() && gone.Error() == ResultStatus::notFound);
	EBDB_CHECK(created->Commit().IsOk());
}


EBDB_TEST(SplitsKeepTheFirstAndLastKeysReachable) {
	FaultInjectingFileSystem fileSystem(5);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("edges", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	// The empty key sorts first and the all-0xFF key of the maximum length sorts last; both sit at the leaf edges.
	const std::string smallest;
	const std::string largest(config.maximumKeyBytes, static_cast<char>(0xFF));
	RowMap model;
	InsertRowsCommitEach(*created, 0, 150, tree, config.maximumKeyBytes, model);
	for (const std::string& key : {smallest, largest}) {
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes("edge")) == ResultStatus::ok);
		EBDB_CHECK(created->Commit().IsOk());
		model[key] = "edge";
	}

	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
	EBDB_CHECK(rows.IsOk() && rows->begin()->first == smallest);
	EBDB_CHECK(rows.IsOk() && rows->rbegin()->first == largest);

	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> first = created->Find(tree, Bytes(smallest), value);
	EBDB_CHECK(first.IsOk() && *first == 4);
	Result<std::size_t> last = created->Find(tree, Bytes(largest), value);
	EBDB_CHECK(last.IsOk() && *last == 4);
}


EBDB_TEST(EqualLengthKeysSplitIntoManyLeaves) {
	FaultInjectingFileSystem fileSystem(6);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("many", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	// Inserted in descending order, so that every split happens at the left edge of a leaf.
	RowMap model;
	for (std::size_t index = 400; index > 0; index--) {
		const std::string key = Padded(index * 7, config.maximumKeyBytes);
		const std::string value = "v" + std::to_string(index);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		EBDB_CHECK(created->Commit().IsOk());
		model[key] = value;
	}
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);

	// Every key is found, and an absent key between two present ones is not.
	std::vector<uint8> value(config.maximumInlineValueBytes);
	for (std::size_t index = 1; index <= 400; index += 37) {
		Result<std::size_t> length = created->Find(tree, Bytes(Padded(index * 7, config.maximumKeyBytes)), value);
		EBDB_CHECK(length.IsOk());
	}
	Result<std::size_t> absent = created->Find(tree, Bytes(Padded(8, config.maximumKeyBytes)), value);
	EBDB_CHECK(!absent.IsOk() && absent.Error() == ResultStatus::notFound);
}


EBDB_TEST(RangeScanCrossesLeaves) {
	FaultInjectingFileSystem fileSystem(7);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("range", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());
	RowMap model;
	InsertRowsCommitEach(*created, 0, 300, tree, config.maximumKeyBytes, model);

	// A bounded scan starting between keys: 50 (inclusive) up to 250 (exclusive).
	const std::string start = Padded(50, config.maximumKeyBytes);
	const std::string end = Padded(250, config.maximumKeyBytes);
	std::vector<uint8> workspace(created->CursorWorkspaceBytes());
	std::vector<uint8> keyBuffer(config.maximumKeyBytes);
	std::vector<uint8> valueBuffer(config.maximumInlineValueBytes);
	const std::vector<uint8> startBytes = Bytes(start);
	const std::vector<uint8> endBytes = Bytes(end);
	Result<EBDB::Cursor> cursor = created->OpenCursor(tree, startBytes, endBytes, workspace);
	EBDB_CHECK(cursor.IsOk());
	if (!cursor.IsOk()) {
		return;
	}
	std::size_t seen = 0;
	std::string previous;
	while (true) {
		Result<std::optional<EBDB::CursorRow>> row = cursor->Next(keyBuffer, valueBuffer);
		EBDB_CHECK(row.IsOk());
		if (!row.IsOk() || !row->has_value()) {
			break;
		}
		const std::string key = EBDB::Test::Text(std::span<const uint8>(keyBuffer).first((*row)->keyLength));
		EBDB_CHECK(key >= start && key < end);
		EBDB_CHECK(previous.empty() || previous < key);
		previous = key;
		seen += 1;
	}
	EBDB_CHECK(seen == 200);

	// Without an end key the scan runs to the last row.
	const std::vector<uint8> tailStart = Bytes(Padded(290, config.maximumKeyBytes));
	Result<EBDB::Cursor> tail = created->OpenCursor(tree, tailStart, std::nullopt, workspace);
	EBDB_CHECK(tail.IsOk());
	if (tail.IsOk()) {
		std::size_t tailSeen = 0;
		while (true) {
			Result<std::optional<EBDB::CursorRow>> row = tail->Next(keyBuffer, valueBuffer);
			EBDB_CHECK(row.IsOk());
			if (!row.IsOk() || !row->has_value()) {
				break;
			}
			tailSeen += 1;
		}
		EBDB_CHECK(tailSeen == 10);
	}
}


EBDB_TEST(DeletingEveryRowLeavesAnEmptyTreeThatAcceptsNewRows) {
	FaultInjectingFileSystem fileSystem(8);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("drain", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());
	RowMap model;
	InsertRowsCommitEach(*created, 0, 300, tree, config.maximumKeyBytes, model);

	// Even rows first, then odd ones: the leaves thin out and merge or redistribute as they go.
	std::vector<std::size_t> order;
	for (std::size_t index = 0; index < 300; index += 2) {
		order.push_back(index);
	}
	for (std::size_t index = 1; index < 300; index += 2) {
		order.push_back(index);
	}
	std::size_t removed = 0;
	for (const std::size_t index : order) {
		const std::string key = Padded(index, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		Result<bool> wasPresent = created->Delete(tree, Bytes(key));
		EBDB_CHECK(wasPresent.IsOk() && *wasPresent);
		EBDB_CHECK(created->Commit().IsOk());
		model.erase(key);
		removed += 1;
		if (removed % 60 == 0) {
			Result<RowMap> rows = ReadAllRows(*created, tree, config);
			EBDB_CHECK(rows.IsOk() && *rows == model);
		}
	}

	Result<RowMap> empty = ReadAllRows(*created, tree, config);
	EBDB_CHECK(empty.IsOk() && empty->empty());
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> gone = created->Find(tree, Bytes(Padded(5, config.maximumKeyBytes)), value);
	EBDB_CHECK(!gone.IsOk() && gone.Error() == ResultStatus::notFound);

	InsertRowsCommitEach(*created, 1000, 1005, tree, config.maximumKeyBytes, model);
	Result<RowMap> again = ReadAllRows(*created, tree, config);
	EBDB_CHECK(again.IsOk() && *again == model && again->size() == 5);
}


EBDB_TEST(OldSnapshotKeepsItsRowsAfterLaterCommits) {
	FaultInjectingFileSystem fileSystem(9);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("history", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());
	RowMap model;
	InsertRowsCommitEach(*created, 0, 100, tree, config.maximumKeyBytes, model);

	Result<EBDB::Snapshot> snapshot = created->OpenSnapshot();
	EBDB_CHECK(snapshot.IsOk());
	if (!snapshot.IsOk()) {
		return;
	}
	const RowMap before = model;

	// Later commits rewrite every leaf path and remove or change half of the rows.
	for (std::size_t index = 0; index < 100; index++) {
		const std::string key = Padded(index, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		if (index % 2 == 1) {
			EBDB_CHECK(created->Delete(tree, Bytes(key)).IsOk());
			model.erase(key);
		} else {
			EBDB_CHECK(created->Update(tree, Bytes(key), Bytes("new")) == ResultStatus::ok);
			model[key] = "new";
		}
		EBDB_CHECK(created->Commit().IsOk());
	}
	InsertRowsCommitEach(*created, 100, 140, tree, config.maximumKeyBytes, model);

	std::vector<uint8> value(config.maximumInlineValueBytes);
	for (const auto& [key, expected] : before) {
		Result<std::size_t> length = snapshot->Find(tree, Bytes(key), value);
		EBDB_CHECK(length.IsOk() && EBDB::Test::Text(std::span<const uint8>(value).first(*length)) == expected);
	}
	Result<std::size_t> newRow = snapshot->Find(tree, Bytes(Padded(120, config.maximumKeyBytes)), value);
	EBDB_CHECK(!newRow.IsOk() && newRow.Error() == ResultStatus::notFound);
	Result<RowMap> current = ReadAllRows(*created, tree, config);
	EBDB_CHECK(current.IsOk() && *current == model);
}


EBDB_TEST(FrameShortageGivesNoMemoryAndAbortKeepsCommittedRows) {
	FaultInjectingFileSystem fileSystem(10);
	Config config = SmallDatabaseConfig();
	config.frameCount = 16U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("small", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());
	RowMap model;
	InsertRowsCommitEach(*created, 0, 20, tree, config.maximumKeyBytes, model);

	// One batch that never commits: the cache runs out of room for dirty pages, which is an error and not a fault.
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	std::size_t inserted = 0;
	ResultStatus failure = ResultStatus::ok;
	for (std::size_t index = 100; index < 200; index++) {
		failure = created->Insert(tree, Bytes(Padded(index, config.maximumKeyBytes)), Bytes("batch"));
		if (failure != ResultStatus::ok) {
			break;
		}
		inserted += 1;
	}
	EBDB_CHECK(failure == ResultStatus::outOfMemory);
	EBDB_CHECK(inserted > 0);
	EBDB_CHECK(created->Abort() == ResultStatus::ok);

	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);

	// The database still works after the abort.
	InsertRowsCommitEach(*created, 300, 305, tree, config.maximumKeyBytes, model);
	rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


EBDB_TEST(RefusedArgumentsLeaveTheTreeAlone) {
	FaultInjectingFileSystem fileSystem(11);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}

	// Writes need a batch, and a batch takes one open at a time.
	const ResultStatus outside = created->Insert(1U, Bytes("a"), Bytes("b"));
	EBDB_CHECK(outside == ResultStatus::invalidArgument);
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const ResultStatus twice = created->Begin();
	EBDB_CHECK(twice == ResultStatus::tooManyTransactions);

	const TreeId tree = TreeOrZero(created->CreateTree("guarded", TreeKind::ordered));
	EBDB_CHECK(tree != 0);
	EBDB_CHECK(created->Commit().IsOk());

	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const std::string longKey(config.maximumKeyBytes + 1, 'k');
	const ResultStatus tooLongKey = created->Insert(tree, Bytes(longKey), Bytes("v"));
	EBDB_CHECK(tooLongKey == ResultStatus::invalidArgument);
	const std::string longValue(config.maximumValueBytes + 1, 'v');
	const ResultStatus tooLongValue = created->Insert(tree, Bytes("k"), Bytes(longValue));
	EBDB_CHECK(tooLongValue == ResultStatus::invalidArgument);
	Result<bool> absent = created->Delete(tree, Bytes("nothing"));
	EBDB_CHECK(absent.IsOk() && !*absent);
	EBDB_CHECK(created->Abort() == ResultStatus::ok);

	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && rows->empty());

	// A value one byte past the inline limit is not refused. It is kept in overflow pages and reads back equal.
	const std::string overflowValue(config.maximumInlineValueBytes + 1, 'o');
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Insert(tree, Bytes("overflow"), Bytes(overflowValue)) == ResultStatus::ok);
	EBDB_CHECK(created->Commit().IsOk());
	Result<EBDB::Snapshot> view = created->OpenSnapshot();
	EBDB_CHECK(view.IsOk());
	if (!view.IsOk()) {
		return;
	}
	std::vector<uint8> readBack(config.maximumValueBytes);
	Result<std::size_t> readLength = view->Find(tree, Bytes("overflow"), readBack);
	EBDB_CHECK(readLength.IsOk() && EBDB::Test::Text(std::span<const uint8>(readBack).first(*readLength)) == overflowValue);

	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const std::string tooLongName(65, 'n');
	Result<TreeId> badName = created->CreateTree(tooLongName, TreeKind::ordered);
	EBDB_CHECK(!badName.IsOk() && badName.Error() == ResultStatus::invalidArgument);
	Result<TreeId> emptyName = created->CreateTree("", TreeKind::ordered);
	EBDB_CHECK(!emptyName.IsOk() && emptyName.Error() == ResultStatus::invalidArgument);
	EBDB_CHECK(created->Abort() == ResultStatus::ok);
}


// Commits the open batch. A commit that fails before its record is written leaves the batch open, so it is aborted here and its status is
// returned.
ResultStatus CommitOrAbort(Database& database) {
	Result<EBDB::CommitReceipt> receipt = database.Commit();
	if (receipt.IsOk()) {
		return ResultStatus::ok;
	}
	const ResultStatus status = receipt.Error();
	EBDB_CHECK(database.Abort() == ResultStatus::ok);
	return status;
}


// The segment files the store holds, counted from the directory listing. Retirement leaves gaps in the sequence numbers, so the count cannot
// assume a run of consecutive names.
std::size_t SegmentFileCount(IFileSystem& fileSystem) {
	DirectoryHandle handle {};
	if (fileSystem.OpenDirectory("", handle) != ResultStatus::ok) {
		return 0;
	}
	std::size_t count = 0;
	std::array<char, 64> nameBuffer {};
	DirectoryEntry entry {};
	while (fileSystem.ReadDirectory(handle, entry, nameBuffer) == ResultStatus::ok) {
		const std::size_t length = std::min<std::size_t>(entry.nameLength, nameBuffer.size() - 1);
		const std::string_view name(nameBuffer.data(), length);
		if (EBDB::Storage::ParseSegmentFileName(name).has_value()) {
			count += 1;
		}
	}
	fileSystem.CloseDirectory(handle);
	return count;
}


// Fills a store of eight segments, two of them kept free, and runs four steps without retries. Fill until the first filled commit. Delete
// about 70% of the rows, one per commit, spread over the key range. Update existing rows for 500 commits. Insert until filled again. Each
// commit of the delete and update steps must return ok; the store never holds more segment files than maximumSegments.
EBDB_TEST(FilledStoreCleansItselfWithoutWedging) {
	FaultInjectingFileSystem fileSystem(12);
	Config config = SmallDatabaseConfig();
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("wedge", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::string value(config.maximumInlineValueBytes, 'w');
	const std::string updated(config.maximumInlineValueBytes, 'u');
	RowMap model;
	std::size_t peakSegments = 0;
	std::size_t otherStatuses = 0;
	ResultStatus status = ResultStatus::ok;

	// 1. Fill until the first filled commit.
	std::size_t next = 0;
	while (next < 4000) {
		const std::string key = Padded(next, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		peakSegments = std::max(peakSegments, SegmentFileCount(fileSystem));
		if (status != ResultStatus::ok) {
			break;
		}
		model[key] = value;
		next += 1;
	}
	const bool filledFirst = status == ResultStatus::filled;
	const std::size_t filledRows = model.size();

	// 2. Delete about 70% of the rows, one per commit. Every delete must be ok.
	std::vector<std::string> keys;
	for (const auto& [key, ignored] : model) {
		keys.push_back(key);
	}
	std::size_t deleted = 0;
	std::size_t deleteRefused = 0;
	for (std::size_t index = 0; index < keys.size(); index++) {
		if (index % 10 >= 7) {
			continue;
		}
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Delete(tree, Bytes(keys[index])).IsOk());
		status = CommitOrAbort(*created);
		peakSegments = std::max(peakSegments, SegmentFileCount(fileSystem));
		if (status == ResultStatus::ok) {
			model.erase(keys[index]);
			deleted += 1;
		} else {
			deleteRefused += 1;
			otherStatuses += status == ResultStatus::filled ? 0 : 1;
		}
	}

	// 3. Update existing rows, one per commit, for 500 commits. Every update must be ok.
	std::vector<std::string> remaining;
	for (const auto& [key, ignored] : model) {
		remaining.push_back(key);
	}
	std::size_t updates = 0;
	std::size_t updateRefused = 0;
	for (std::size_t step = 0; step < 500; step++) {
		const std::string key = remaining[step % remaining.size()];
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Update(tree, Bytes(key), Bytes(updated)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		peakSegments = std::max(peakSegments, SegmentFileCount(fileSystem));
		if (status == ResultStatus::ok) {
			model[key] = updated;
			updates += 1;
		} else {
			updateRefused += 1;
			otherStatuses += status == ResultStatus::filled ? 0 : 1;
		}
	}

	// 4. Insert until a commit is filled. Inserts must succeed again after the deletes.
	std::size_t inserted = 0;
	bool insertFilled = false;
	for (std::size_t step = 0; step < 4000 && !insertFilled; step++) {
		const std::string key = Padded(10000 + step, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		peakSegments = std::max(peakSegments, SegmentFileCount(fileSystem));
		if (status == ResultStatus::ok) {
			model[key] = value;
			inserted += 1;
		} else {
			insertFilled = true;
			otherStatuses += status == ResultStatus::filled ? 0 : 1;
		}
	}

	EBDB_CHECK(filledFirst);
	EBDB_CHECK(deleted > filledRows / 2);
	EBDB_CHECK(deleteRefused == 0);
	EBDB_CHECK(updateRefused == 0);
	EBDB_CHECK(updates == 500);
	EBDB_CHECK(inserted > 0);
	EBDB_CHECK(insertFilled);
	EBDB_CHECK(otherStatuses == 0);
	EBDB_CHECK(peakSegments <= config.maximumSegments);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


// Begins a batch and returns how many cleaning commits the Begin ran. Each commit takes one sequence number, and a Begin commits nothing else.
uint64 BeginCountingCleaning(Database& database, const EBDB::DatabaseCore& core) {
	const uint64 before = core.store.LastCommitSequence();
	EBDB_CHECK(database.Begin() == ResultStatus::ok);
	return core.store.LastCommitSequence() - before;
}


// A full store of overflow values, driven through a fill, updates of a fifth of the rows, and deletes of the others. Every commit must return
// the status the workload expects, and the rows must match the model at the end. The table never goes past the user limit, and Begin runs
// cleaning commits under pressure. The reserve is a parameter, so the same workload runs with two reserved segments and with three.
void RunFilledStoreWorkload(uint32 reservedSegments) {
	FaultInjectingFileSystem fileSystem(31);
	Config config = SmallDatabaseConfig();
	config.frameCount = 16U;
	config.maximumValueBytes = 2400U;
	config.maximumSegments = 8U;
	config.reservedSegments = reservedSegments;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("victim", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	// Values of 2400 bytes sit in overflow pages, which stay live as long as their row does. With 1200-byte values the fill left the
	// smallest victim at 9 live pages, which is not more than the 16 frames.
	const std::string value(config.maximumValueBytes, 'v');
	const std::string updated(config.maximumValueBytes, 'u');
	RowMap model;
	std::size_t peakEntries = 0;

	// 1. Insert one row per commit until the first filled commit.
	ResultStatus status = ResultStatus::ok;
	std::size_t next = 0;
	while (next < 4000) {
		const std::string key = Padded(next, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		if (status != ResultStatus::ok) {
			break;
		}
		model[key] = value;
		next += 1;
	}
	EBDB_CHECK(status == ResultStatus::filled);
	EBDB_CHECK(model.size() > 20);

	// 2. The table is checked after the fill. Its usage never exceeds the user limit, and the cleaning of Begin is what keeps the fill going.
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*created);
	EBDB::Test::VerifyStorage(*created, fileSystem);
	const std::size_t limit = config.maximumSegments - config.reservedSegments + 1;
	peakEntries = core.usageCount;
	EBDB_CHECK(peakEntries <= limit);

	// 3. Update every fifth row, one per commit, for 1500 commits. The other rows stay where the fill put them. An update refused with filled
	// is not checked: the model keeps only the updates that returned ok.
	std::vector<std::string> keys;
	for (const auto& [key, ignored] : model) {
		keys.push_back(key);
	}
	std::vector<std::string> hot;
	for (std::size_t index = 0; index < keys.size(); index++) {
		if (index % 5 == 0) {
			hot.push_back(keys[index]);
		}
	}
	uint64 cleaningCommits = 0;
	for (std::size_t step = 0; step < 1500; step++) {
		const std::string key = hot[step % hot.size()];
		cleaningCommits += BeginCountingCleaning(*created, core);
		EBDB_CHECK(created->Update(tree, Bytes(key), Bytes(updated)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		peakEntries = std::max(peakEntries, core.usageCount);
		if (status == ResultStatus::ok) {
			model[key] = updated;
		}
	}

	// 4. The pressure was reached: Begin ran at least one cleaning commit during the updates.
	EBDB_CHECK(cleaningCommits > 0);
	EBDB_CHECK(peakEntries <= limit);

	// 5. Delete the rows the updates did not touch, one per commit. Every delete must return ok, and the table must shrink below its peak.
	std::size_t deleted = 0;
	std::size_t deleteRefused = 0;
	for (std::size_t index = 0; index < keys.size(); index++) {
		if (index % 5 == 0) {
			continue;
		}
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Delete(tree, Bytes(keys[index])).IsOk());
		status = CommitOrAbort(*created);
		peakEntries = std::max(peakEntries, core.usageCount);
		if (status == ResultStatus::ok) {
			model.erase(keys[index]);
			deleted += 1;
		} else {
			deleteRefused += 1;
		}
	}
	EBDB_CHECK(deleteRefused == 0);
	EBDB_CHECK(deleted > 0);
	EBDB_CHECK(core.usageCount < peakEntries);
	EBDB_CHECK(peakEntries <= limit);
	EBDB::Test::VerifyStorage(*created, fileSystem);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


EBDB_TEST(FilledStoreKeepsDeletingAndFreeingSpace) {
	RunFilledStoreWorkload(2U);
}


EBDB_TEST(FilledStoreWithThreeReservedSegmentsKeepsDeletingAndFreeingSpace) {
	RunFilledStoreWorkload(3U);
}


// A snapshot opened before the fill keeps the victim's segment, so Begin cannot retire the victim, and the fill builds a victim with more live
// pages than frames. While the snapshot is open, a growing commit and a delete that needs the reserve are refused with filled, and a
// non-growing commit is refused once the table is past the user limit. Cleaning commits of Begin may use the table up to maximumSegments,
// and the table never goes past that. Once the snapshot closes, the first Begin runs more than one cleaning commit to retire the victim,
// the deletes succeed, and the table shrinks.
EBDB_TEST(SnapshotHeldVictimRefusesGrowthThenRetires) {
	FaultInjectingFileSystem fileSystem(33);
	Config config = SmallDatabaseConfig();
	config.frameCount = 16U;
	config.maximumValueBytes = 2400U;
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("held", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::size_t limit = config.maximumSegments - config.reservedSegments + 1;
	const std::string value(config.maximumValueBytes, 'v');
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*created);
	RowMap model;
	std::size_t peakEntries = 0;

	// 1. Fill until the first filled commit, with no snapshot open.
	ResultStatus status = ResultStatus::ok;
	std::size_t next = 0;
	while (next < 4000) {
		const std::string key = Padded(next, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		peakEntries = std::max(peakEntries, core.usageCount);
		if (status != ResultStatus::ok) {
			break;
		}
		model[key] = value;
		next += 1;
	}
	EBDB_CHECK(status == ResultStatus::filled);
	EBDB_CHECK(model.size() > 20);
	EBDB_CHECK(core.usageCount <= limit);
	EBDB::Test::VerifyStorage(*created, fileSystem);

	// 2. The snapshot opens on the filled tree, so it holds the pages the fill wrote. Each delete copies a path, and the pages it replaces stay
	// held, so cleaning cannot reclaim them while the snapshot is open.
	Result<EBDB::Snapshot> opened = created->OpenSnapshot();
	EBDB_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		return;
	}
	std::optional<EBDB::Snapshot> snapshot(std::move(*opened));

	// 3. Deletes while the snapshot is open. Each one keeps the table within maximumSegments. A delete that needs the reserve
	// is refused with filled, and the loop stops there.
	std::vector<std::string> keys;
	for (const auto& [key, ignored] : model) {
		keys.push_back(key);
	}
	std::size_t index = 0;
	bool deleteFilled = false;
	while (index < keys.size() && !deleteFilled) {
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Delete(tree, Bytes(keys[index])).IsOk());
		status = CommitOrAbort(*created);
		if (status == ResultStatus::ok) {
			model.erase(keys[index]);
		} else {
			EBDB_CHECK(status == ResultStatus::filled);
			deleteFilled = true;
		}
		peakEntries = std::max(peakEntries, core.usageCount);
		EBDB_CHECK(core.usageCount <= config.maximumSegments);
		index += 1;
	}
	EBDB_CHECK(deleteFilled);
	EBDB_CHECK(core.usageCount >= limit);

	// 4. A growing commit is refused with filled too, while the snapshot is open.
	const std::string grownKey = Padded(next, config.maximumKeyBytes);
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Insert(tree, Bytes(grownKey), Bytes(value)) == ResultStatus::ok);
	EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::filled);

	// 5. Close the snapshot. The deletes that were refused, and the rest, now succeed, and the table shrinks below its peak.
	snapshot.reset();
	for (const std::string& key : keys) {
		if (model.count(key) == 0) {
			continue;
		}
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Delete(tree, Bytes(key)).IsOk());
		EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
		model.erase(key);
	}
	EBDB_CHECK(core.usageCount < peakEntries);
	EBDB::Test::VerifyStorage(*created, fileSystem);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


// A cleaning commit of Begin that admission refuses with filled leaves nothing behind: Begin still opens the batch, the store stays usable, and
// the deletes that fit succeed. The store is filled with a snapshot open on the filled tree, so the cleaner has no segment it may retire. Once
// the snapshot closes, the rest of the rows are deleted and the rows match the model.
EBDB_TEST(CleaningCommitRefusedByAdmissionLeavesStoreUsable) {
	FaultInjectingFileSystem fileSystem(39);
	Config config = SmallDatabaseConfig();
	config.frameCount = 16U;
	config.maximumValueBytes = 2400U;
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("refused", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::string value(config.maximumValueBytes, 'v');
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*created);
	RowMap model;

	// 1. Fill until the first filled commit, with no snapshot open.
	ResultStatus status = ResultStatus::ok;
	std::size_t next = 0;
	while (next < 4000) {
		const std::string key = Padded(next, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		if (status != ResultStatus::ok) {
			break;
		}
		model[key] = value;
		next += 1;
	}
	EBDB_CHECK(status == ResultStatus::filled);
	EBDB_CHECK(model.size() > 20);

	// 2. Hold the filled tree with a snapshot. Each Begin must open its batch, and each delete is ok or refused with filled. Some delete fits.
	Result<EBDB::Snapshot> opened = created->OpenSnapshot();
	EBDB_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		return;
	}
	std::optional<EBDB::Snapshot> snapshot(std::move(*opened));
	std::vector<std::string> keys;
	for (const auto& [key, ignored] : model) {
		keys.push_back(key);
	}
	std::size_t deleted = 0;
	std::size_t index = 0;
	bool refused = false;
	while (index < keys.size() && !refused) {
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->InBatch());
		EBDB_CHECK(created->Delete(tree, Bytes(keys[index])).IsOk());
		status = CommitOrAbort(*created);
		if (status == ResultStatus::ok) {
			model.erase(keys[index]);
			deleted += 1;
		} else {
			EBDB_CHECK(status == ResultStatus::filled);
			refused = true;
		}
		EBDB_CHECK(core.usageCount <= config.maximumSegments);
		index += 1;
	}
	EBDB_CHECK(deleted > 0);
	EBDB_CHECK(refused);

	// 3. After the refusal, the next Begin still opens while the snapshot is open. Its cleaning is refused or it moves nothing, and the batch is
	// aborted without a change. Then, once the snapshot closes, every remaining row is deleted, and the rows match the model.
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->InBatch());
	EBDB_CHECK(created->Abort() == ResultStatus::ok);
	EBDB_CHECK(core.usageCount <= config.maximumSegments);
	snapshot.reset();
	for (const std::string& key : keys) {
		if (model.count(key) == 0) {
			continue;
		}
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Delete(tree, Bytes(key)).IsOk());
		EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
		model.erase(key);
	}
	EBDB::Test::VerifyStorage(*created, fileSystem);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


// The fewest live pages of a segment other than the one the store writes into, which is the victim the cleaner picks under pressure. Empty when
// no other segment holds a live page.
std::optional<uint32> FewestLivePages(const EBDB::DatabaseCore& core) {
	std::optional<uint32> fewest;
	for (std::size_t index = 0; index < core.usageCount; index++) {
		const EBDB::Storage::UsageEntry& entry = core.usageEntries[index];
		if (entry.segmentSequence == core.store.CurrentSegmentSequence() || entry.liveCount == 0) {
			continue;
		}
		if (!fewest.has_value() || entry.liveCount < *fewest) {
			fewest = entry.liveCount;
		}
	}
	return fewest;
}


// Begin retires a victim that holds more live pages than the batch has frames, in several cleaning commits of one Begin. The frame count is
// the smallest the configuration accepts. The fill inserts only, so every segment is dense, and it stops at the first Begin that runs a
// cleaning commit. That Begin must have run more than one cleaning commit for a victim larger than the frames. The deletes that follow keep
// succeeding, the victim retires, and the rows match the model.
EBDB_TEST(BeginRetiresVictimLargerThanFrames) {
	FaultInjectingFileSystem fileSystem(37);
	Config config = SmallDatabaseConfig();
	config.frameCount = static_cast<uint32>(EBDB::Detail::MinimumFrameCount);
	config.maximumValueBytes = 2400U;
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("retire", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::string value(config.maximumValueBytes, 'v');
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*created);
	RowMap model;
	std::size_t peakEntries = 0;

	// 1. Insert one row per commit. Before each Begin, the fewest live pages are read. The first Begin that runs a cleaning commit ends the fill,
	// and the batch it opened is aborted: it holds no change.
	std::size_t next = 0;
	uint64 cleanedBegin = 0;
	uint32 victimLive = 0;
	while (next < 4000 && cleanedBegin == 0) {
		const std::string key = Padded(next, config.maximumKeyBytes);
		const std::optional<uint32> fewest = FewestLivePages(core);
		cleanedBegin = BeginCountingCleaning(*created, core);
		if (cleanedBegin > 0) {
			victimLive = fewest.value_or(0U);
			break;
		}
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		const ResultStatus status = CommitOrAbort(*created);
		peakEntries = std::max(peakEntries, core.usageCount);
		if (status != ResultStatus::ok) {
			EBDB_CHECK(status == ResultStatus::filled);
			break;
		}
		model[key] = value;
		next += 1;
	}
	EBDB_CHECK(cleanedBegin > 0);
	EBDB_CHECK(model.size() > 20);
	EBDB_CHECK(core.usageCount <= config.maximumSegments);
	peakEntries = std::max(peakEntries, core.usageCount);
	EBDB_CHECK(created->InBatch());
	EBDB_CHECK(created->Abort() == ResultStatus::ok);

	// 2. The Begin that cleaned ran more than one cleaning commit for a victim larger than the frames.
	EBDB_CHECK(cleanedBegin > 1);
	EBDB_CHECK(victimLive > config.frameCount);

	// 3. Delete every row, one per commit. Each delete must succeed, and the victim retires.
	std::vector<std::string> keys;
	for (const auto& [key, ignored] : model) {
		keys.push_back(key);
	}
	for (const std::string& key : keys) {
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Delete(tree, Bytes(key)).IsOk());
		EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
		peakEntries = std::max(peakEntries, core.usageCount);
		model.erase(key);
	}
	EBDB_CHECK(core.usageCount < peakEntries);
	EBDB::Test::VerifyStorage(*created, fileSystem);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


// Under pressure, a user commit with no change writes no commit while an open snapshot keeps the victim's segment. The fill runs with no
// snapshot, so the store sits at its limit, and the snapshot then opens on the filled tree. Begin cleans nothing, because the snapshot keeps
// the victim. The commit that follows has no change, so it writes a commit only when its cleaning relocates pages, and it must write none.
EBDB_TEST(UserCommitUnderPressureRelocatesNothingForSnapshotKeptVictim) {
	FaultInjectingFileSystem fileSystem(40);
	Config config = SmallDatabaseConfig();
	config.frameCount = 16U;
	config.maximumValueBytes = 2400U;
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("kept", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::string value(config.maximumValueBytes, 'v');
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*created);
	RowMap model;

	// 1. Fill until the first filled commit, with no snapshot open. The store is then under pressure, with a victim to clean.
	ResultStatus status = ResultStatus::ok;
	std::size_t next = 0;
	while (next < 4000) {
		const std::string key = Padded(next, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		if (status != ResultStatus::ok) {
			break;
		}
		model[key] = value;
		next += 1;
	}
	EBDB_CHECK(status == ResultStatus::filled);
	EBDB_CHECK(model.size() > 20);
	EBDB_CHECK(EBDB::Detail::UnderPressure(core));
	EBDB_CHECK(FewestLivePages(core).has_value());

	// 2. The snapshot holds the filled tree. Begin cleans nothing, and the commit that follows changes nothing, so the store writes no commit.
	Result<EBDB::Snapshot> opened = created->OpenSnapshot();
	EBDB_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		return;
	}
	std::optional<EBDB::Snapshot> snapshot(std::move(*opened));
	const uint64 beforeBegin = core.store.LastCommitSequence();
	const std::size_t usageBefore = core.usageCount;
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(core.store.LastCommitSequence() == beforeBegin);
	EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
	EBDB_CHECK(core.store.LastCommitSequence() == beforeBegin);
	EBDB_CHECK(core.usageCount == usageBefore);

	// 3. Close the snapshot. The rows read back as the model, and the storage checks pass.
	snapshot.reset();
	EBDB::Test::VerifyStorage(*created, fileSystem);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


// The live pages the usage table records for the segment, or nothing when the table holds no entry for it.
std::optional<uint32> UsageLivePages(const EBDB::DatabaseCore& core, uint64 segmentSequence) {
	for (std::size_t index = 0; index < core.usageCount; index++) {
		const EBDB::Storage::UsageEntry& entry = core.usageEntries[index];
		if (entry.segmentSequence == segmentSequence) {
			return entry.liveCount;
		}
	}
	return std::nullopt;
}


// A snapshot keeps the segment of the rows it was opened on, and the victim choice must pass that segment by. The row written before the
// snapshot sits in the kept segment, which has few live pages, so the old choice would pick it. The store then moves on to two later segments,
// all full of live pages. The cleaning threshold is raised, so a user commit cleans before the store is under pressure, and that commit must
// relocate pages out of a later segment: it writes a commit, the kept segment keeps its live pages, and the snapshot still reads its row.
EBDB_TEST(CommitCleansLaterSegmentWhileSnapshotKeepsEarlierOne) {
	FaultInjectingFileSystem fileSystem(41);
	Config config = SmallDatabaseConfig();
	config.frameCount = 16U;
	config.maximumValueBytes = 2400U;
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	config.cleanThreshold = 6U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("later", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::string value(config.maximumValueBytes, 'v');
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*created);
	RowMap model;

	// 1. One early row, then the snapshot on the segment that holds it.
	const std::string earlyKey = Padded(0, config.maximumKeyBytes);
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Insert(tree, Bytes(earlyKey), Bytes(value)) == ResultStatus::ok);
	EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
	model[earlyKey] = value;
	const uint64 keptSequence = core.store.CurrentSegmentSequence();
	Result<EBDB::Snapshot> opened = created->OpenSnapshot();
	EBDB_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		return;
	}
	std::optional<EBDB::Snapshot> snapshot(std::move(*opened));
	EBDB_CHECK(UsageLivePages(core, keptSequence).has_value());

	// 2. Inserts under the snapshot until the store has moved two segments past the kept one.
	std::size_t next = 1;
	while (core.store.CurrentSegmentSequence() < keptSequence + 2) {
		EBDB_CHECK(next < 4000);
		const std::string key = Padded(next, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
		model[key] = value;
		next += 1;
	}
	const std::optional<uint32> keptLive = UsageLivePages(core, keptSequence);
	EBDB_CHECK(keptLive.has_value());

	// 3. A user commit with no change. Its cleaning must move pages out of a later segment, which writes a commit.
	const uint64 beforeCommit = core.store.LastCommitSequence();
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
	EBDB_CHECK(core.store.LastCommitSequence() > beforeCommit);
	EBDB_CHECK(UsageLivePages(core, keptSequence) == keptLive);
	EBDB_CHECK(EBDB::Detail::TableHolds(core, keptSequence));

	// 4. The snapshot still reads its row, and after it closes the rows match the model.
	std::vector<uint8> readBack(config.maximumValueBytes);
	Result<std::size_t> readLength = snapshot->Find(tree, Bytes(earlyKey), readBack);
	EBDB_CHECK(readLength.IsOk() && *readLength == config.maximumValueBytes);
	snapshot.reset();
	EBDB::Test::VerifyStorage(*created, fileSystem);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


// The same snapshot, but the store reaches pressure, so Begin cleans before the batch opens and picks the victim with the fewest live pages.
// The kept segment has the fewest, so the old choice picks it and gives it up. The first Begin under pressure must run a cleaning commit that
// relocates pages out of a later segment, and the kept segment must keep its live pages.
EBDB_TEST(BeginCleansLaterSegmentUnderPressureWhileSnapshotKeepsEarlierOne) {
	FaultInjectingFileSystem fileSystem(42);
	Config config = SmallDatabaseConfig();
	config.frameCount = 16U;
	config.maximumValueBytes = 2400U;
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("pressure", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::string value(config.maximumValueBytes, 'v');
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*created);
	RowMap model;

	// 1. One early row, then the snapshot on the segment that holds it.
	const std::string earlyKey = Padded(0, config.maximumKeyBytes);
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Insert(tree, Bytes(earlyKey), Bytes(value)) == ResultStatus::ok);
	EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
	model[earlyKey] = value;
	const uint64 keptSequence = core.store.CurrentSegmentSequence();
	Result<EBDB::Snapshot> opened = created->OpenSnapshot();
	EBDB_CHECK(opened.IsOk());
	if (!opened.IsOk()) {
		return;
	}
	std::optional<EBDB::Snapshot> snapshot(std::move(*opened));

	// 2. Inserts under the snapshot until the store has moved four segments past the kept one. Then the store holds five segments, and it is
	// under pressure: the next Begin cleans.
	std::size_t next = 1;
	while (core.store.CurrentSegmentSequence() < keptSequence + 4) {
		EBDB_CHECK(next < 4000);
		const std::string key = Padded(next, config.maximumKeyBytes);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
		model[key] = value;
		next += 1;
	}
	EBDB_CHECK(EBDB::Detail::UnderPressure(core));
	const std::optional<uint32> keptLive = UsageLivePages(core, keptSequence);
	EBDB_CHECK(keptLive.has_value());

	// 3. The first Begin under pressure runs cleaning commits, and the kept segment keeps its live pages.
	EBDB_CHECK(BeginCountingCleaning(*created, core) > 0);
	EBDB_CHECK(UsageLivePages(core, keptSequence) == keptLive);
	EBDB_CHECK(EBDB::Detail::TableHolds(core, keptSequence));
	EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);

	// 4. The snapshot still reads its row, and after it closes the rows match the model.
	std::vector<uint8> readBack(config.maximumValueBytes);
	Result<std::size_t> readLength = snapshot->Find(tree, Bytes(earlyKey), readBack);
	EBDB_CHECK(readLength.IsOk() && *readLength == config.maximumValueBytes);
	snapshot.reset();
	EBDB::Test::VerifyStorage(*created, fileSystem);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
}


// A store whose reserve is below two segments is refused at open, because cleaning would have no segment of its own.
EBDB_TEST(ReservedSegmentsBelowTwoAreRefused) {
	FaultInjectingFileSystem fileSystem(35);
	Config config = SmallDatabaseConfig();
	config.reservedSegments = 1U;
	std::vector<uint8> arena;
	Result<Database> refused = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(!refused.IsOk());

	FaultInjectingFileSystem validSystem(36);
	Config valid = SmallDatabaseConfig();
	valid.reservedSegments = 2U;
	Result<Database> created = CreateIn(validSystem, valid, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Close() == ResultStatus::ok);
	std::vector<uint8> openArena;
	Result<Database> reopened = OpenIn(validSystem, config, openArena);
	EBDB_CHECK(!reopened.IsOk());
}


// Values longer than the inline limit live in overflow pages. They are written, deleted and replaced like rows, cleaning moves their pages,
// and they read back equal after a reopen. The store is small, so the fill reaches filled and the later steps clean under pressure.
EBDB_TEST(OverflowValuesSurviveReplacementCleaningAndReopen) {
	FaultInjectingFileSystem fileSystem(21);
	Config config = SmallDatabaseConfig();
	config.maximumSegments = 8U;
	config.reservedSegments = 2U;
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("overflow", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	const std::string large(config.maximumValueBytes, 'L');
	RowMap model;

	// 1. Fill with alternating large and inline values until a commit is filled.
	ResultStatus status = ResultStatus::ok;
	std::size_t next = 0;
	while (next < 2000) {
		const std::string key = Padded(next, config.maximumKeyBytes);
		const std::string value = next % 2 == 0 ? large : std::string(config.maximumInlineValueBytes, 'i');
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		status = CommitOrAbort(*created);
		if (status != ResultStatus::ok) {
			break;
		}
		model[key] = value;
		next += 1;
	}
	EBDB_CHECK(status == ResultStatus::filled);
	EBDB_CHECK(model.size() > 20);

	// 2. Delete 40% of the rows, one per commit. Every delete must be ok.
	std::vector<std::string> keys;
	for (const auto& [key, ignored] : model) {
		keys.push_back(key);
	}
	for (std::size_t index = 0; index < keys.size(); index++) {
		if (index % 5 >= 2) {
			continue;
		}
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Delete(tree, Bytes(keys[index])).IsOk());
		EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
		model.erase(keys[index]);
	}

	// 3. Replace the remaining values for 300 commits. A replacement never takes more pages than the row it replaces, so every one is ok:
	// a large value becomes large or inline, an inline value stays inline.
	std::vector<std::string> remaining;
	for (const auto& [key, ignored] : model) {
		remaining.push_back(key);
	}
	for (std::size_t step = 0; step < 300; step++) {
		const std::string key = remaining[step % remaining.size()];
		const bool wasLarge = model[key].size() > config.maximumInlineValueBytes;
		const bool becomesLarge = wasLarge && step % 2 == 0;
		const std::string value = becomesLarge
			? std::string(config.maximumValueBytes, static_cast<char>('a' + step % 26))
			: std::string(config.maximumInlineValueBytes, static_cast<char>('a' + step % 26));
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Update(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		EBDB_CHECK(CommitOrAbort(*created) == ResultStatus::ok);
		model[key] = value;
	}

	// 4. Every row reads back equal, then again after a close and a reopen.
	std::size_t largeRows = 0;
	for (const auto& [key, value] : model) {
		largeRows += value.size() > config.maximumInlineValueBytes ? 1 : 0;
	}
	EBDB_CHECK(largeRows > 0);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
	EBDB_CHECK(created->Close() == ResultStatus::ok);

	std::vector<uint8> reopenedArena;
	Result<Database> reopened = OpenIn(fileSystem, config, reopenedArena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	Result<TreeId> found = reopened->FindTree("overflow");
	EBDB_CHECK(found.IsOk() && *found == tree);
	Result<RowMap> afterReopen = ReadAllRows(*reopened, tree, config);
	EBDB_CHECK(afterReopen.IsOk() && *afterReopen == model);
}


// The largest value must fit the overflow pages of one batch. A configuration whose largest value needs one page more than the batch
// holds has no arena, and the store is not created. The largest value that fits exactly is still accepted.
EBDB_TEST(LargestValueNeedingMoreOverflowPagesThanABatchHoldsIsRefused) {
	Config config = SmallDatabaseConfig();
	config.maximumKeyBytes = 64U;
	config.maximumOverflowPagesPerBatch = 8U;
	const std::size_t capacity = EBDB::Detail::ChunkCapacity(config, config.maximumKeyBytes);
	EBDB_CHECK(capacity > 0);

	config.maximumValueBytes = static_cast<uint32>(config.maximumOverflowPagesPerBatch * capacity);
	EBDB_CHECK(EBDB::Database::RequiredArenaBytes(config) > 0);

	config.maximumValueBytes = static_cast<uint32>(config.maximumOverflowPagesPerBatch * capacity + 1U);
	EBDB_CHECK(EBDB::Database::RequiredArenaBytes(config) == 0);
	FaultInjectingFileSystem fileSystem(32);
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(!created.IsOk());
}


// The commit that retires segments is durable before the files go, so a removal the medium refuses leaves the commit successful: its receipt
// says the retirement failed, and the store stays usable. The file stays until the next open sweeps it, and the rows read back as committed.
EBDB_TEST(RefusedRemovalIsReportedAndSweptAtNextOpen) {
	FaultInjectingFileSystem fileSystem(31);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId tree = TreeOrZero(created->CreateTree("retire", TreeKind::ordered));
	EBDB_CHECK(created->Commit().IsOk());

	// Sixteen keys updated again and again: the segments they leave behind die, and each roll checkpoints them for retirement.
	RowMap model;
	fileSystem.refuseRemovals = true;
	std::size_t reported = 0;
	for (std::size_t step = 0; step < 300; step++) {
		const std::string key = Padded(step % 16, config.maximumKeyBytes);
		const std::string value = "r" + std::to_string(step);
		EBDB_CHECK(created->Begin() == ResultStatus::ok);
		EBDB_CHECK(created->Update(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		Result<EBDB::CommitReceipt> receipt = created->Commit();
		EBDB_CHECK(receipt.IsOk());
		if (receipt.IsOk() && receipt->retirementFailed) {
			reported += 1;
		}
		model[key] = value;
	}
	fileSystem.refuseRemovals = false;
	EBDB_CHECK(reported > 0);
	Result<RowMap> rows = ReadAllRows(*created, tree, config);
	EBDB_CHECK(rows.IsOk() && *rows == model);
	EBDB_CHECK(created->Close() == ResultStatus::ok);

	std::vector<uint8> reopenArena;
	Result<Database> reopened = OpenIn(fileSystem, config, reopenArena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	EBDB::Test::VerifyStorage(*reopened, fileSystem);
	Result<RowMap> reopenedRows = ReadAllRows(*reopened, tree, config);
	EBDB_CHECK(reopenedRows.IsOk() && *reopenedRows == model);
}


EBDB_TEST(BatchesCommitSeveralTreesTogetherOrNotAtAll) {
	FaultInjectingFileSystem fileSystem(12);
	const Config config = SmallDatabaseConfig();
	std::vector<uint8> arena;
	Result<Database> created = CreateIn(fileSystem, config, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	const TreeId first = TreeOrZero(created->CreateTree("first", TreeKind::ordered));
	const TreeId second = TreeOrZero(created->CreateTree("second", TreeKind::ordered));
	EBDB_CHECK(created->Insert(first, Bytes("a"), Bytes("1")) == ResultStatus::ok);
	EBDB_CHECK(created->Insert(second, Bytes("b"), Bytes("2")) == ResultStatus::ok);
	EBDB_CHECK(created->Commit().IsOk());

	// An aborted batch changes both trees, and neither change survives.
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Update(first, Bytes("a"), Bytes("x")) == ResultStatus::ok);
	EBDB_CHECK(created->Insert(second, Bytes("c"), Bytes("3")) == ResultStatus::ok);
	EBDB_CHECK(created->Abort() == ResultStatus::ok);
	Result<RowMap> firstRows = ReadAllRows(*created, first, config);
	EBDB_CHECK(firstRows.IsOk() && *firstRows == (RowMap {{"a", "1"}}));

	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Update(first, Bytes("a"), Bytes("x")) == ResultStatus::ok);
	EBDB_CHECK(created->Insert(second, Bytes("c"), Bytes("3")) == ResultStatus::ok);
	EBDB_CHECK(created->Commit().IsOk());
	EBDB_CHECK(created->Close() == ResultStatus::ok);

	std::vector<uint8> reopenedArena;
	Result<Database> reopened = OpenIn(fileSystem, config, reopenedArena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	Result<RowMap> afterFirst = ReadAllRows(*reopened, first, config);
	EBDB_CHECK(afterFirst.IsOk() && *afterFirst == (RowMap {{"a", "x"}}));
	Result<RowMap> afterSecond = ReadAllRows(*reopened, second, config);
	EBDB_CHECK(afterSecond.IsOk() && *afterSecond == (RowMap {{"b", "2"}, {"c", "3"}}));
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
