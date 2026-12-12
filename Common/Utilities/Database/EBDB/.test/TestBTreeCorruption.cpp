#include <Utilities/Database/EBDB/BTree/Node.h>
#include <Utilities/Database/EBDB/BTree/Overflow.h>
#include <Utilities/Database/EBDB/Config.h>
#include <Utilities/Database/EBDB/DatabaseCleaning.h>
#include <Utilities/Database/EBDB/Database.h>
#include <Utilities/Database/EBDB/Storage/FileAccess.h>
#include <Utilities/Database/EBDB/Storage/FileNames.h>
#include <Utilities/Database/EBDB/Storage/Format.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "DatabaseSupport.h"
#include "DatabaseTest.h"
#include "FaultInjectingFileSystem.h"


// Corruption checks: a store is damaged in ways a power cut or a bad cluster can produce, and every damaged read must fail with
// dataCorrupted. The patches change one page of the newest commit and repair the checksums that cover it, so the page reads as valid
// and only the node and reference checks can refuse it. The control test first shows that an unchanged patch still reads back.
// The layout names come from the format (Storage/Format.h, BTree/Node.h), so the test writes the bytes that the format defines.


namespace {


using EBDB::Config;
using EBDB::Database;
using EBDB::TreeId;
using EBDB::TreeKind;
using EBDB::Test::Bytes;
using EBDB::Test::FaultInjectingFileSystem;
using EBDB::Test::SmallDatabaseConfig;
namespace storage = EBDB::Storage;
namespace btree = EBDB::BTree;


constexpr uint64 CorruptionIdentity = 0xDB0000000004ULL;
// Enough rows, with full-size values, for a tree of three levels: a root, two internal nodes, and about forty leaves.
constexpr std::size_t RowCount = 150U;
// Record type byte of a commit record (Format.md, "Commit record").
constexpr uint8 CommitRecordType = 2U;
constexpr std::size_t NodeEntriesOffset = storage::PageHeaderBytes + btree::NodeHeaderBytes;


// The commit record of the newest commit in the newest segment, and where its pages are.
struct NewestRecord {
	uint64 commitSequence = 0;
	std::size_t slot = 0;
	std::size_t pageCount = 0;
	std::size_t recordLength = 0;
	std::size_t rootPayloadLength = 0;
};


// Where one entry of a node page sits, given as offsets within the page.
struct EntrySite {
	std::size_t keyOffset = 0;
	std::size_t keyLength = 0;
	std::size_t valueOffset = 0;
	std::size_t valueLength = 0;
};


// The root and catalog references of the newest commit: the slot of the catalog's root page and the slot of the tree's root page.
struct RootSlots {
	uint32 catalog = 0;
	uint32 tree = 0;
	uint32 usage = 0;
};


template <typename Integer>
Integer LoadLittleEndian(std::span<const uint8> bytes, std::size_t offset) {
	return ByteConverter::Get<Integer, ByteOrder::little>(bytes, offset);
}


template <typename Integer>
void StoreLittleEndian(std::span<uint8> bytes, std::size_t offset, Integer value) {
	ByteConverter::Put<Integer, ByteOrder::little>(bytes, offset, value);
}


// The newest segment is the highest sequence whose file exists. Retirement removes the oldest segments, so the files need not start at
// sequence zero, and a gap below the newest one is not the end of the store.
uint64 NewestSegment(IFileSystem& fileSystem) {
	constexpr uint64 ProbedSequences = 512U;
	uint64 newest = 0;
	for (uint64 sequence = 0; sequence < ProbedSequences; sequence++) {
		const std::optional<storage::FileName> name = storage::SegmentFileName(sequence);
		if (!name) {
			break;
		}
		const Result<bool> exists = storage::PathExists(fileSystem, name->Text());
		if (!exists.IsOk()) {
			break;
		}
		if (*exists) {
			newest = sequence;
		}
	}
	return newest;
}


std::vector<uint8> ReadWholeFile(IFileSystem& fileSystem, std::string_view name) {
	FileStat stat;
	EBDB_CHECK(fileSystem.Stat(name, stat) == ResultStatus::ok);
	std::vector<uint8> bytes(static_cast<std::size_t>(stat.size), uint8 {0});
	FileHandle handle;
	EBDB_CHECK(fileSystem.Open(name, OpenMode::read, handle) == ResultStatus::ok);
	const Result<bool> filled = storage::ReadFully(fileSystem, handle, 0, bytes);
	EBDB_CHECK(filled.IsOk() && *filled);
	EBDB_CHECK(fileSystem.Close(handle) == ResultStatus::ok);
	return bytes;
}


// The newest commit record of a segment: the valid record with the highest commit sequence. A record is valid when its
// checksum verifies, which tells it apart from a page whose first byte happens to be the record type.
NewestRecord FindNewestRecord(std::span<const uint8> file, std::size_t pageSize) {
	NewestRecord newest;
	const std::size_t slots = file.size() / pageSize - 1;
	for (std::size_t slot = 0; slot < slots; slot++) {
		const std::span<const uint8> record = file.subspan((slot + 1) * pageSize);
		if (record[0] != CommitRecordType) {
			continue;
		}
		const storage::CommitRecordHeader header = storage::CommitRecordHeader::Decode(record);
		if (header.recordLength < storage::CommitRecordHeaderBytes || header.recordLength > record.size()) {
			continue;
		}
		if (!storage::BlockChecksumMatches(record.first(header.recordLength), storage::CommitRecordChecksumOffset)) {
			continue;
		}
		if (newest.recordLength == 0 || header.commitSequence > newest.commitSequence) {
			newest.commitSequence = header.commitSequence;
			newest.slot = slot;
			newest.pageCount = header.pageCount;
			newest.recordLength = header.recordLength;
			newest.rootPayloadLength = header.rootPayloadLength;
		}
	}
	return newest;
}


// Walks the entries of a node page to the one with the given index.
EntrySite EntryOf(std::span<const uint8> page, std::size_t index) {
	std::size_t offset = NodeEntriesOffset;
	EntrySite site;
	for (std::size_t current = 0;; current++) {
		const std::size_t keyLength = LoadLittleEndian<uint16>(page, offset);
		const std::size_t valueLength = LoadLittleEndian<uint16>(page, offset + 2);
		site.keyOffset = offset + btree::EntryHeaderBytes;
		site.keyLength = keyLength;
		site.valueOffset = site.keyOffset + keyLength;
		site.valueLength = valueLength;
		if (current == index) {
			return site;
		}
		offset = site.valueOffset + valueLength;
	}
}


// Rewrites the page at slot of the newest segment, and repairs the checksums that cover it: the page's own checksum, the
// record's entry for the page, and the record's checksum. The store then reads the page as valid, so the damage is only
// visible to the node checks. The page must belong to the newest commit, because an earlier record would no longer chain.
template <typename Patch>
void PatchPageOfNewestCommit(FaultInjectingFileSystem& fileSystem, const Config& config, uint32 slot, Patch&& patch) {
	const std::size_t pageSize = config.segmentStore.pageSize;
	const uint64 segment = NewestSegment(fileSystem);
	const std::optional<storage::FileName> name = storage::SegmentFileName(segment);
	EBDB_CHECK(name.has_value());
	if (!name) {
		return;
	}
	std::vector<uint8> file = ReadWholeFile(fileSystem, name->Text());
	const NewestRecord record = FindNewestRecord(file, pageSize);
	EBDB_CHECK(record.recordLength > 0);
	EBDB_CHECK(slot + record.pageCount >= record.slot && slot < record.slot);
	if (record.recordLength == 0 || slot >= record.slot || slot + record.pageCount < record.slot) {
		return;
	}

	const std::span<uint8> page = std::span<uint8>(file).subspan((slot + 1) * pageSize, pageSize);
	patch(page);
	storage::SealBlock(page, storage::PageChecksumOffset);

	const std::span<uint8> recordBytes = std::span<uint8>(file).subspan((record.slot + 1) * pageSize, record.recordLength);
	const std::size_t pageIndex = slot + record.pageCount - record.slot;
	StoreLittleEndian<uint32>(
		recordBytes,
		storage::CommitRecordChecksumListOffset + storage::CommitRecordChecksumEntryBytes * pageIndex,
		LoadLittleEndian<uint32>(page, storage::PageChecksumOffset));
	storage::SealBlock(recordBytes, storage::CommitRecordChecksumOffset);
	fileSystem.SetContent(name->Text(), file);
}


RootSlots FindRootSlots(IFileSystem& fileSystem, const Config& config) {
	const std::size_t pageSize = config.segmentStore.pageSize;
	const uint64 segment = NewestSegment(fileSystem);
	const std::optional<storage::FileName> name = storage::SegmentFileName(segment);
	const std::vector<uint8> file = ReadWholeFile(fileSystem, name->Text());
	const NewestRecord record = FindNewestRecord(file, pageSize);
	const std::size_t rootOffset = (record.slot + 1) * pageSize + storage::CommitRecordHeaderBytes
		+ storage::CommitRecordChecksumEntryBytes * record.pageCount;
	const std::span<const uint8> root = std::span<const uint8>(file).subspan(rootOffset, record.rootPayloadLength);

	RootSlots slots;
	slots.catalog = LoadLittleEndian<uint32>(root, 8);
	// The usage reference follows the 12-byte catalog reference in the root payload.
	slots.usage = LoadLittleEndian<uint32>(root, 12 + 8);
	const std::span<const uint8> catalogPage = std::span<const uint8>(file).subspan((slots.catalog + 1) * pageSize, pageSize);
	const EntrySite first = EntryOf(catalogPage, 0);
	// A catalog value ends with the 12-byte root reference of its tree.
	slots.tree = LoadLittleEndian<uint32>(catalogPage, first.valueOffset + first.valueLength - btree::ReferenceBytes + 8);
	return slots;
}


// The slot of an overflow page that the newest commit wrote. The commit's pages are the slots just below its commit record.
uint32 OverflowSlotOfNewestCommit(IFileSystem& fileSystem, const Config& config) {
	const std::size_t pageSize = config.segmentStore.pageSize;
	const uint64 segment = NewestSegment(fileSystem);
	const std::optional<storage::FileName> name = storage::SegmentFileName(segment);
	EBDB_CHECK(name.has_value());
	if (!name) {
		return 0;
	}
	const std::vector<uint8> file = ReadWholeFile(fileSystem, name->Text());
	const NewestRecord record = FindNewestRecord(file, pageSize);
	EBDB_CHECK(record.recordLength > 0 && record.slot >= record.pageCount);
	for (std::size_t slot = record.slot - record.pageCount; slot < record.slot; slot++) {
		const std::span<const uint8> page = std::span<const uint8>(file).subspan((slot + 1) * pageSize, pageSize);
		const storage::PageHeader header = storage::PageHeader::Decode(page);
		if (header.type == EBDB::PageType::overflow) {
			return static_cast<uint32>(slot);
		}
	}
	EBDB_CHECK(false);
	return 0;
}


// Offset of the value of the first overflow descriptor in a node page, or nothing when the node holds none.
std::optional<std::size_t> FirstDescriptorValueOffset(std::span<const uint8> page) {
	const std::size_t count = LoadLittleEndian<uint16>(page, storage::PageHeaderBytes + btree::CountOffset);
	std::size_t offset = storage::PageHeaderBytes + btree::NodeHeaderBytes;
	for (std::size_t index = 0; index < count; index++) {
		const std::size_t keyLength = LoadLittleEndian<uint16>(page, offset + btree::KeyLengthOffset);
		const std::size_t rawValueLength = LoadLittleEndian<uint16>(page, offset + btree::ValueLengthOffset);
		const std::size_t valueOffset = offset + btree::EntryHeaderBytes + keyLength;
		const std::size_t valueLength = rawValueLength & btree::ValueLengthMask;
		if ((rawValueLength & btree::OverflowFlag) != 0) {
			return valueOffset;
		}
		offset = valueOffset + valueLength;
	}
	return std::nullopt;
}


// The slot of a data page of the newest commit that holds an overflow descriptor.
uint32 DescriptorSlotOfNewestCommit(IFileSystem& fileSystem, const Config& config) {
	const std::size_t pageSize = config.segmentStore.pageSize;
	const uint64 segment = NewestSegment(fileSystem);
	const std::optional<storage::FileName> name = storage::SegmentFileName(segment);
	EBDB_CHECK(name.has_value());
	if (!name) {
		return 0;
	}
	const std::vector<uint8> file = ReadWholeFile(fileSystem, name->Text());
	const NewestRecord record = FindNewestRecord(file, pageSize);
	EBDB_CHECK(record.recordLength > 0 && record.slot >= record.pageCount);
	for (std::size_t slot = record.slot - record.pageCount; slot < record.slot; slot++) {
		const std::span<const uint8> page = std::span<const uint8>(file).subspan((slot + 1) * pageSize, pageSize);
		const storage::PageHeader header = storage::PageHeader::Decode(page);
		if (header.type == EBDB::PageType::data && FirstDescriptorValueOffset(page).has_value()) {
			return static_cast<uint32>(slot);
		}
	}
	EBDB_CHECK(false);
	return 0;
}


// Inserts RowCount rows into a tree, one commit per row, so that the tree spreads over several leaves.
void InsertRows(Database& database, TreeId tree, const Config& config) {
	for (std::size_t index = 0; index < RowCount; index++) {
		const std::string digits = std::to_string(index);
		const std::string key = "k" + std::string(3 - digits.size(), '0') + digits;
		const std::string value(config.maximumInlineValueBytes, static_cast<char>('a' + index % 26));
		EBDB_CHECK(database.Begin() == ResultStatus::ok);
		EBDB_CHECK(database.Insert(tree, Bytes(key), Bytes(value)) == ResultStatus::ok);
		EBDB_CHECK(database.Commit().IsOk());
	}
}


// Builds a store with one tree of RowCount rows, spread over several leaves. The last commit inserts a row that sorts
// after all the others, so the path to it, the root, and the catalog are all rewritten in that commit. With
// lastCreatesTree the last commit creates a second tree instead, which rewrites the catalog and leaves the tree alone.
TreeId BuildStore(
	FaultInjectingFileSystem& fileSystem,
	const Config& config,
	bool lastCreatesTree,
	TreeId* createdSecond = nullptr,
	std::size_t lastValueBytes = 0)
{
	const std::string lastValue = lastValueBytes == 0 ? std::string("end") : std::string(lastValueBytes, 'z');
	std::vector<uint8> arena(Database::RequiredArenaBytes(config), uint8 {0});
	Result<Database> created = Database::Create(fileSystem, "", config, CorruptionIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return 0;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	Result<TreeId> tree = created->CreateTree("t", TreeKind::ordered);
	EBDB_CHECK(tree.IsOk());
	EBDB_CHECK(created->Commit().IsOk());
	if (!tree.IsOk()) {
		return 0;
	}
	InsertRows(*created, *tree, config);
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	if (lastCreatesTree) {
		Result<TreeId> second = created->CreateTree("u", TreeKind::ordered);
		EBDB_CHECK(second.IsOk());
		if (second.IsOk() && createdSecond != nullptr) {
			*createdSecond = *second;
		}
	} else {
		EBDB_CHECK(created->Insert(*tree, Bytes("~last"), Bytes(lastValue)) == ResultStatus::ok);
	}
	EBDB_CHECK(created->Commit().IsOk());
	return *tree;
}


// Builds a store with two trees of RowCount rows each. The last commit inserts a row into the second tree, so the second
// tree's root and the catalog are rewritten in the newest commit, while the first tree's nodes stay in older commits.
void BuildTwoTrees(FaultInjectingFileSystem& fileSystem, const Config& config, TreeId& first, TreeId& second) {
	std::vector<uint8> arena(Database::RequiredArenaBytes(config), uint8 {0});
	Result<Database> created = Database::Create(fileSystem, "", config, CorruptionIdentity, arena);
	EBDB_CHECK(created.IsOk());
	if (!created.IsOk()) {
		return;
	}
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	Result<TreeId> firstCreated = created->CreateTree("a", TreeKind::ordered);
	EBDB_CHECK(firstCreated.IsOk());
	EBDB_CHECK(created->Commit().IsOk());
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	Result<TreeId> secondCreated = created->CreateTree("b", TreeKind::ordered);
	EBDB_CHECK(secondCreated.IsOk());
	EBDB_CHECK(created->Commit().IsOk());
	if (!firstCreated.IsOk() || !secondCreated.IsOk()) {
		return;
	}
	first = *firstCreated;
	second = *secondCreated;
	InsertRows(*created, first, config);
	InsertRows(*created, second, config);
	EBDB_CHECK(created->Begin() == ResultStatus::ok);
	EBDB_CHECK(created->Insert(second, Bytes("~last"), Bytes("end")) == ResultStatus::ok);
	EBDB_CHECK(created->Commit().IsOk());
}


// The whole file of a segment, by its sequence.
std::vector<uint8> ReadSegmentFile(IFileSystem& fileSystem, uint64 sequence) {
	const std::optional<storage::FileName> name = storage::SegmentFileName(sequence);
	EBDB_CHECK(name.has_value());
	if (!name) {
		return {};
	}
	return ReadWholeFile(fileSystem, name->Text());
}


// The page at a slot of a segment file. Slots start after the segment's first page, as the store lays them out.
std::span<const uint8> PageIn(std::span<const uint8> file, std::size_t pageSize, uint32 slot) {
	return file.subspan((static_cast<std::size_t>(slot) + 1) * pageSize, pageSize);
}


// Opens the store again with a cold cache, so that every node is read from the store as it now is on disk.
Result<Database> Reopen(FaultInjectingFileSystem& fileSystem, const Config& config, std::vector<uint8>& arena) {
	arena.assign(Database::RequiredArenaBytes(config), uint8 {0});
	return Database::Open(fileSystem, "", config, arena);
}


// Marks the value of entry index of a node as pending: its sequence becomes the pending marker, which only a batch frame may
// carry. The slot is left alone, so the reference still looks like a plain child.
void MarkEntryPending(std::span<uint8> page, std::size_t index) {
	const EntrySite site = EntryOf(page, index);
	for (std::size_t offset = 0; offset < 8; offset++) {
		page[site.valueOffset + offset] = 0xFF;
	}
}


}  // namespace


EBDB_TEST(RepairedPagesReadBackUnchanged) {
	// The control for every corruption test below: with a patch that changes nothing, the repaired checksums must verify
	// and the row inserted by the last commit must be readable. Otherwise a corruption result would prove nothing.
	FaultInjectingFileSystem fileSystem(101);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, slots.tree, [](std::span<uint8>) {});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> length = reopened->Find(tree, Bytes("~last"), value);
	EBDB_CHECK(length.IsOk() && *length == 3);
}


EBDB_TEST(UsedBytesPastThePayloadAreCorrupted) {
	FaultInjectingFileSystem fileSystem(102);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	// Used bytes at payload offset 2 claim more than the page's payload holds.
	PatchPageOfNewestCommit(fileSystem, config, slots.tree, [](std::span<uint8> page) {
		StoreLittleEndian<uint16>(page, storage::PageHeaderBytes + 2, 0xFFFF);
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> found = reopened->Find(tree, Bytes("~last"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(KeyLengthPastTheEndIsCorrupted) {
	FaultInjectingFileSystem fileSystem(103);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	// The first entry of the tree's root claims a key longer than the whole node.
	PatchPageOfNewestCommit(fileSystem, config, slots.tree, [](std::span<uint8> page) {
		StoreLittleEndian<uint16>(page, NodeEntriesOffset, 0xFFFF);
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> found = reopened->Find(tree, Bytes("~last"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(PendingReferenceInACommittedNodeIsCorrupted) {
	// The pending entry is the root's first child. Find("~last") follows the last child only, so no read ever takes the
	// pending reference: the node check on the committed root is the only thing that can refuse this store.
	FaultInjectingFileSystem fileSystem(104);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, slots.tree, [](std::span<uint8> page) {
		MarkEntryPending(page, 0);
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> found = reopened->Find(tree, Bytes("~last"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(PendingReferenceOnTheSearchPathIsCorrupted) {
	// The pending entry is the child the search follows. The node check refuses the root first; this test also covers the
	// reference check in Acquire, which refuses the pending child when the search reaches it if the node check is off.
	FaultInjectingFileSystem fileSystem(108);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, slots.tree, [](std::span<uint8> page) {
		const std::size_t count = LoadLittleEndian<uint16>(page, storage::PageHeaderBytes);
		MarkEntryPending(page, count - 1);
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> found = reopened->Find(tree, Bytes("~last"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(ChildWithItsParentsLevelIsCorrupted) {
	FaultInjectingFileSystem fileSystem(105);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	const std::size_t pageSize = config.segmentStore.pageSize;
	const std::vector<uint8> file = ReadWholeFile(fileSystem, storage::SegmentFileName(NewestSegment(fileSystem))->Text());
	const std::span<const uint8> rootPage = std::span<const uint8>(file).subspan((slots.tree + 1) * pageSize, pageSize);
	const std::size_t count = LoadLittleEndian<uint16>(rootPage, storage::PageHeaderBytes);
	const EntrySite last = EntryOf(rootPage, count - 1);
	const uint32 childSlot = LoadLittleEndian<uint32>(rootPage, last.valueOffset + btree::ReferenceBytes - 4);
	const uint8 rootLevel = rootPage[1];
	EBDB_CHECK(rootLevel == 2);

	// The root's last child is an internal node, so its entries stay valid whatever its level says. Its level is made equal
	// to the root's: only the level check can refuse it, since the entries of a node are read the same at any level.
	PatchPageOfNewestCommit(fileSystem, config, childSlot, [rootLevel](std::span<uint8> page) {
		page[1] = rootLevel;
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> found = reopened->Find(tree, Bytes("~last"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(CatalogValueOneByteLongIsCorrupted) {
	// The catalog leaf holds two rows: tree t, whose value is cut to one byte, and tree u, which stays valid. Reading u
	// reaches the leaf but never decodes row t, so only the node check on the leaf can refuse the read. Without that check
	// the valid row u would be found.
	FaultInjectingFileSystem fileSystem(106);
	const Config config = SmallDatabaseConfig();
	TreeId second = 0;
	const TreeId tree = BuildStore(fileSystem, config, true, &second);
	EBDB_CHECK(tree != 0 && second != 0 && second != tree);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, slots.catalog, [](std::span<uint8> page) {
		// Row t keeps its key and its first value byte (the kind); its value length becomes one. Row u moves up to follow
		// it. The used bytes shrink by the bytes row t gives up, so the walk still ends exactly at the used bytes.
		const EntrySite first = EntryOf(page, 0);
		const EntrySite rest = EntryOf(page, 1);
		const std::size_t firstEnd = first.valueOffset + first.valueLength;
		const std::size_t restEnd = rest.valueOffset + rest.valueLength;
		const std::size_t newFirstEnd = first.valueOffset + 1;
		const std::vector<uint8> restBytes(page.begin() + static_cast<std::ptrdiff_t>(firstEnd),
			page.begin() + static_cast<std::ptrdiff_t>(restEnd));
		StoreLittleEndian<uint16>(page, first.keyOffset - 2, 1);
		std::ranges::copy(restBytes, page.subspan(newFirstEnd).begin());
		const std::size_t used = LoadLittleEndian<uint16>(page, storage::PageHeaderBytes + 2);
		StoreLittleEndian<uint16>(page, storage::PageHeaderBytes + 2, static_cast<uint16>(used - (firstEnd - newFirstEnd)));
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> found = reopened->Find(second, Bytes("k000"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(ReferenceToAnotherTreesNodeIsCorrupted) {
	// The first tree reads its first child, so that node is cached and was checked for the first tree. The second tree's
	// root is then patched, with repaired checksums, to name the same node as its first child. Reading the second tree
	// through it must refuse the node: it belongs to another tree, even though the cache already holds it as checked.
	FaultInjectingFileSystem fileSystem(109);
	const Config config = SmallDatabaseConfig();
	TreeId first = 0;
	TreeId second = 0;
	BuildTwoTrees(fileSystem, config, first, second);
	EBDB_CHECK(first != 0 && second != 0 && first != second);
	const std::size_t pageSize = config.segmentStore.pageSize;
	const RootSlots slots = FindRootSlots(fileSystem, config);
	const std::vector<uint8> newestFile = ReadSegmentFile(fileSystem, NewestSegment(fileSystem));
	// The catalog's rows are ordered by tree id, so row 0 is the first tree and row 1 the second.
	const std::span<const uint8> catalogPage = PageIn(newestFile, pageSize, slots.catalog);
	const EntrySite firstRow = EntryOf(catalogPage, 0);
	const EntrySite secondRow = EntryOf(catalogPage, 1);
	const btree::PageReference firstRoot = btree::ReadReference(
		catalogPage.subspan(firstRow.valueOffset + firstRow.valueLength - btree::ReferenceBytes, btree::ReferenceBytes));
	const btree::PageReference secondRoot = btree::ReadReference(
		catalogPage.subspan(secondRow.valueOffset + secondRow.valueLength - btree::ReferenceBytes, btree::ReferenceBytes));

	const std::vector<uint8> firstFile = ReadSegmentFile(fileSystem, firstRoot.address.segmentSequence);
	const std::span<const uint8> firstRootPage = PageIn(firstFile, pageSize, firstRoot.address.slot);
	EBDB_CHECK(firstRootPage[1] == 2);
	const EntrySite firstRootFirst = EntryOf(firstRootPage, 0);
	const btree::PageReference sharedChild = btree::ReadReference(
		firstRootPage.subspan(firstRootFirst.valueOffset, btree::ReferenceBytes));
	EBDB_CHECK(!sharedChild.pending);
	// The shared child is an internal node of level 1: the level the second root's child must have.
	const std::vector<uint8> sharedFile = ReadSegmentFile(fileSystem, sharedChild.address.segmentSequence);
	EBDB_CHECK(PageIn(sharedFile, pageSize, sharedChild.address.slot)[1] == 1);

	const std::span<const uint8> secondRootPage = PageIn(newestFile, pageSize, secondRoot.address.slot);
	EBDB_CHECK(secondRootPage[1] == 2);
	PatchPageOfNewestCommit(fileSystem, config, secondRoot.address.slot, [sharedChild](std::span<uint8> page) {
		const EntrySite site = EntryOf(page, 0);
		btree::WriteReference(page.subspan(site.valueOffset, btree::ReferenceBytes), sharedChild);
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	// The first tree reads the shared node, which caches it as checked for the first tree.
	Result<std::size_t> own = reopened->Find(first, Bytes("k000"), value);
	EBDB_CHECK(own.IsOk());
	// The second tree reaches the same node through its own root.
	Result<std::size_t> found = reopened->Find(second, Bytes("k000"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


// The usage table is read at open. Two entries with the same segment sequence break the strictly increasing order that DecodeUsagePayload
// requires, so the store refuses to open.
EBDB_TEST(UsageTableWithRepeatedSegmentIsCorrupted) {
	FaultInjectingFileSystem fileSystem(112);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, slots.usage, [](std::span<uint8> page) {
		// Payload: a 4-byte count, then 20-byte entries that start with the 8-byte segment sequence.
		const std::size_t count = LoadLittleEndian<uint32>(page, storage::PageHeaderBytes);
		EBDB_CHECK(count >= 2);
		const std::size_t first = storage::PageHeaderBytes + 4;
		const std::size_t second = first + 20;
		for (std::size_t offset = 0; offset < 8; offset++) {
			page[second + offset] = page[first + offset];
		}
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(!reopened.IsOk() && reopened.Error() == ResultStatus::dataCorrupted);
}


// Builds a store, patches its first usage entry in the newest commit, and reopens it: the reopen must refuse the table.
template <typename Patch>
void ReopenRefusesFirstUsageEntry(std::uint64_t seed, Patch&& patch) {
	FaultInjectingFileSystem fileSystem(seed);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, slots.usage, [&patch](std::span<uint8> page) {
		// Payload: a 4-byte count, then 20-byte entries: sequence (8), live count (4), zeroed commit (8).
		const std::size_t entry = storage::PageHeaderBytes + 4;
		patch(page, entry);
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(!reopened.IsOk() && reopened.Error() == ResultStatus::dataCorrupted);
}


// Each usage entry is checked against its limit: a live count above the slots of a segment, a live segment that has a zeroed commit,
// and a zeroed segment whose zeroed commit is after every commit. Each case reopens a store whose first entry was patched.
EBDB_TEST(UsageEntriesOutsideTheirLimitsAreCorrupted) {
	const std::size_t slotsPerSegment = SmallDatabaseConfig().segmentStore.segmentSize / SmallDatabaseConfig().segmentStore.pageSize;
	ReopenRefusesFirstUsageEntry(115, [slotsPerSegment](std::span<uint8> page, std::size_t entry) {
		EBDB_CHECK(LoadLittleEndian<uint32>(page, entry + 8) > 0);
		StoreLittleEndian<uint32>(page, entry + 8, static_cast<uint32>(slotsPerSegment + 1));
	});
	ReopenRefusesFirstUsageEntry(116, [](std::span<uint8> page, std::size_t entry) {
		EBDB_CHECK(LoadLittleEndian<uint32>(page, entry + 8) > 0);
		StoreLittleEndian<uint64>(page, entry + 12, 1U);
	});
	ReopenRefusesFirstUsageEntry(117, [](std::span<uint8> page, std::size_t entry) {
		StoreLittleEndian<uint32>(page, entry + 8, 0U);
		StoreLittleEndian<uint64>(page, entry + 12, 0xFFFFFFFFU);
	});
}


// A value of two overflow pages whose chunk length runs past its page. The store opens, and the read of the value must fail with
// dataCorrupted, not return a short or wrong value.
EBDB_TEST(OverflowChunkPastItsPageIsCorrupted) {
	FaultInjectingFileSystem fileSystem(113);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false, nullptr, 900U);
	EBDB_CHECK(tree != 0);
	const uint32 slot = OverflowSlotOfNewestCommit(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, slot, [](std::span<uint8> page) {
		// Overflow payload: a 2-byte key length, the key, the 12-byte next reference, then the 4-byte chunk length.
		const std::size_t keyLength = LoadLittleEndian<uint16>(page, storage::PageHeaderBytes);
		StoreLittleEndian<uint32>(page, storage::PageHeaderBytes + btree::OverflowChunkLengthOffset(keyLength), 0xFFFFFFFFU);
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumValueBytes);
	Result<std::size_t> length = reopened->Find(tree, Bytes("~last"), value);
	EBDB_CHECK(!length.IsOk() && length.Error() == ResultStatus::dataCorrupted);
}


// A descriptor whose total is larger than any value. Cleaning reads the value into a buffer sized by the total, so it must refuse the
// descriptor first: the relocation returns dataCorrupted and does not size a span with the total.
EBDB_TEST(OversizedDescriptorIsCorruptedWhenRelocated) {
	FaultInjectingFileSystem fileSystem(114);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, false, nullptr, 900U);
	EBDB_CHECK(tree != 0);
	// The victim is the head page of the chain: the walk of the chain then stops at once, and the bound is what must refuse the total.
	std::array<uint8, btree::OverflowDescriptorBytes> descriptor {};
	const uint32 leafSlot = DescriptorSlotOfNewestCommit(fileSystem, config);
	PatchPageOfNewestCommit(fileSystem, config, leafSlot, [&descriptor](std::span<uint8> page) {
		const std::optional<std::size_t> valueOffset = FirstDescriptorValueOffset(page);
		EBDB_CHECK(valueOffset.has_value());
		if (valueOffset) {
			std::ranges::copy(page.subspan(*valueOffset, btree::OverflowDescriptorBytes), descriptor.begin());
			StoreLittleEndian<uint32>(page, *valueOffset + btree::OverflowLengthOffset, 0xFFFFFFF0U);
		}
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	EBDB::DatabaseCore& core = EBDB::DatabaseTestAccess::CoreOf(*reopened);
	const EBDB::PageAddress address = btree::DescriptorFirst(descriptor).address;
	Result<EBDB::SlotInspection> inspection = core.store.InspectSlot(address, core.staging);
	EBDB_CHECK(inspection.IsOk());
	if (!inspection.IsOk()) {
		return;
	}
	const std::span<const uint8> page = std::span<const uint8>(core.staging).first(inspection->info.payloadLength);
	Result<EBDB::Detail::RelocationStatus> moved = EBDB::Detail::RelocateOverflowOf(core, address, inspection->info, page);
	EBDB_CHECK(!moved.IsOk() && moved.Error() == ResultStatus::dataCorrupted);
}


EBDB_TEST(CatalogKeyOfTheWrongSizeIsCorrupted) {
	FaultInjectingFileSystem fileSystem(107);
	const Config config = SmallDatabaseConfig();
	const TreeId tree = BuildStore(fileSystem, config, true);
	EBDB_CHECK(tree != 0);
	const RootSlots slots = FindRootSlots(fileSystem, config);
	// The catalog's first row loses its four-byte tree-id key, and the key bytes become the front of its value. The walk
	// stays exact, so the node check passes; the row is then refused because its key is empty and its value no longer
	// decodes. The key check is not separable from the value check here, so the test pins the refusal, not which check.
	PatchPageOfNewestCommit(fileSystem, config, slots.catalog, [](std::span<uint8> page) {
		const EntrySite first = EntryOf(page, 0);
		const std::size_t valueLength = first.keyLength + first.valueLength;
		const std::size_t usedBytes = btree::NodeHeaderBytes + btree::EntryHeaderBytes + valueLength;
		StoreLittleEndian<uint16>(page, storage::PageHeaderBytes, 1);
		StoreLittleEndian<uint16>(page, storage::PageHeaderBytes + 2, static_cast<uint16>(usedBytes));
		StoreLittleEndian<uint16>(page, first.keyOffset - 4, 0);
		StoreLittleEndian<uint16>(page, first.keyOffset - 2, static_cast<uint16>(valueLength));
	});

	std::vector<uint8> arena;
	Result<Database> reopened = Reopen(fileSystem, config, arena);
	EBDB_CHECK(reopened.IsOk());
	if (!reopened.IsOk()) {
		return;
	}
	std::vector<uint8> value(config.maximumInlineValueBytes);
	Result<std::size_t> found = reopened->Find(tree, Bytes("k000"), value);
	EBDB_CHECK(!found.IsOk() && found.Error() == ResultStatus::dataCorrupted);
}


int main(int argc, char** argv) {
	return EBDB::Test::RunAllTests(argc, argv);
}
