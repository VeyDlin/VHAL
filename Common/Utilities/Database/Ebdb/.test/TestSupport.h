#pragma once
#include <Utilities/Data/ByteConverter.h>
#include <Utilities/Database/Ebdb/BTree/Node.h>
#include <Utilities/Database/Ebdb/BTree/Overflow.h>
#include <Utilities/Database/Ebdb/Config.h>
#include <Utilities/Database/Ebdb/Database.h>
#include <Utilities/Database/Ebdb/Operations.h>
#include <Utilities/Database/Ebdb/Storage/FileNames.h>
#include <Utilities/Database/Ebdb/Storage/Format.h>
#include <Utilities/DataTypes.h>
#include <Utilities/FileSystem/Contract/FileSystemTypes.h>
#include <Utilities/FileSystem/Contract/IFileSystem.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "EbdbTestRunner.h"


// Helpers shared by the database tests: a small geometry, byte and text conversion, a seeded random source that gives the same
// sequence on every platform, random keys and values, a full read of one tree through a cursor, and the check of what an open database
// holds on the file system and in its usage table.


namespace Ebdb {


// Test access to the core of an open database. Database declares it a friend, so only the tests can reach the usage table.
struct DatabaseTestAccess {
	static inline Core& CoreOf(Database& database) {
		return *database.core;
	}
};


}  // namespace EBDB


namespace Ebdb::Test {


// Rows of one tree, by key.
using RowMap = std::map<std::string, std::string, std::less<>>;


// Small geometry: 512-byte pages, 63 slots per segment, 32 frames, 16-byte keys. The inline value limit is 80 bytes,
// the least the catalog needs (2-byte header, 64-byte name, 12-byte root). A usage page of 512-byte pages holds 23 segment
// entries, so the segment budget is 16.
inline Config SmallDatabaseConfig() {
	Config config;
	config.segmentStore.pageSize = 512U;
	config.segmentStore.segmentSize = 512U * 64U;
	config.frameCount = 32U;
	config.maximumKeyBytes = 16U;
	config.maximumInlineValueBytes = 80U;
	// Three overflow pages at most: a batch of the model and power-cut tests may hold a few such values.
	config.maximumValueBytes = 1200U;
	config.maximumSegments = 16U;
	return config;
}


inline std::vector<uint8> Bytes(std::string_view text) {
	return std::vector<uint8>(text.begin(), text.end());
}


inline std::string Text(std::span<const uint8> bytes) {
	std::string text;
	for (const uint8 value : bytes) {
		text.push_back(static_cast<char>(value));
	}
	return text;
}


// xorshift64: the same sequence on every platform for one seed.
class Random {
private:
	uint64 state;


public:
	explicit Random(uint64 seed) :
		state(seed * 0x9E3779B97F4A7C15ULL + 1)
	{
	}


	inline uint64 Next() {
		state ^= state << 13;
		state ^= state >> 7;
		state ^= state << 17;
		return state;
	}


	inline std::size_t Below(std::size_t bound) {
		return static_cast<std::size_t>(Next() % bound);
	}
};


// A key of 0..maximumKeyBytes symbols from a three-letter alphabet, so that prefixes are shared and keys collide.
inline std::string RandomKey(Random& random, std::size_t maximumKeyBytes) {
	std::string key(random.Below(maximumKeyBytes + 1), '\0');
	for (char& symbol : key) {
		symbol = static_cast<char>('a' + random.Below(3));
	}
	return key;
}


// A value of 0..maximumValueBytes upper-case letters.
inline std::string RandomValue(Random& random, std::size_t maximumValueBytes) {
	std::string value(random.Below(maximumValueBytes + 1), '\0');
	for (char& symbol : value) {
		symbol = static_cast<char>('A' + random.Below(26));
	}
	return value;
}


// A key of the map, chosen at random. The map must not be empty.
inline std::string ExistingKey(Random& random, const RowMap& rows) {
	RowMap::const_iterator position = rows.begin();
	std::advance(position, static_cast<std::ptrdiff_t>(random.Below(rows.size())));
	return position->first;
}


// Reads every row of a tree, in key order, through a cursor over the whole tree.
inline Result<RowMap> ReadAllRows(Database& database, TreeId tree, const Config& config) {
	std::vector<uint8> workspace(database.CursorWorkspaceBytes());
	std::vector<uint8> keyBuffer(config.maximumKeyBytes);
	std::vector<uint8> valueBuffer(config.maximumValueBytes);
	Result<Cursor> cursor = database.OpenCursor(tree, {}, std::nullopt, workspace);
	if (!cursor.IsOk()) {
		return cursor.Error();
	}
	RowMap rows;
	while (true) {
		Result<std::optional<CursorRow>> row = cursor->Next(keyBuffer, valueBuffer);
		if (!row.IsOk()) {
			return row.Error();
		}
		if (!row->has_value()) {
			return rows;
		}
		const CursorRow& found = **row;
		rows[Text(std::span<const uint8>(keyBuffer).first(found.keyLength))] =
			Text(std::span<const uint8>(valueBuffer).first(found.valueLength));
	}
}


// Walks the committed pages that a database reaches: the catalog, every tree the catalog names, the overflow chains of their rows, and the
// usage page. Each page is counted once in its segment, so the counts are the live pages of every segment.
class LivePageWalk {
private:
	Ebdb::Core* core = nullptr;
	std::vector<uint8> payload;
	std::map<uint64, uint32> liveBySegment;
	std::set<std::pair<uint64, uint32>> visited;


	// Counts the page once. Returns false when it was counted already, which a tree never does.
	inline bool Mark(Ebdb::PageAddress address) {
		if (!visited.insert(std::make_pair(address.segmentSequence, address.slot)).second) {
			return false;
		}
		liveBySegment[address.segmentSequence] += 1;
		return true;
	}


	inline void Node(Ebdb::PageAddress address, uint32 objectId) {
		if (!Mark(address)) {
			return;
		}
		Result<Ebdb::PageInfo> info = core->store.ReadPageWithInfo(address, payload);
		EBDB_CHECK(info.IsOk() && info->type == Ebdb::PageType::data);
		if (!info.IsOk() || info->type != Ebdb::PageType::data) {
			return;
		}
		// The node is copied out: the walk below reads the pages of its children into the same buffer.
		const std::span<const uint8> view = std::span<const uint8>(payload).first(info->payloadLength);
		const std::vector<uint8> image(view.begin(), view.end());
		const std::span<const uint8> node = image;
		const std::size_t count = Ebdb::BTree::NodeCount(node);
		std::size_t offset = Ebdb::BTree::NodeHeaderBytes;
		for (std::size_t index = 0; index < count; index++) {
			const Ebdb::BTree::EntryView entry = Ebdb::BTree::ReadEntry(node, offset);
			offset += entry.length;
			if (info->level > 0) {
				Node(Ebdb::BTree::ReadReference(entry.value).address, objectId);
			} else if (objectId == Ebdb::Detail::CatalogObjectId) {
				const std::optional<Ebdb::Detail::CatalogEntry> row = Ebdb::Detail::DecodeCatalogEntry(entry.value);
				EBDB_CHECK(row.has_value());
				if (row) {
					Node(row->root.address, Ebdb::Detail::TreeIdOf(entry.key));
				}
			} else if (entry.overflow) {
				Chain(entry.value);
			}
		}
	}


	inline void Chain(std::span<const uint8> descriptor) {
		const Ebdb::BTree::PageReference head = Ebdb::BTree::DescriptorFirst(descriptor);
		EBDB_CHECK(!head.pending);
		if (head.pending) {
			return;
		}
		std::size_t remaining = Ebdb::BTree::DescriptorTotal(descriptor);
		Ebdb::PageAddress cursor = head.address;
		while (remaining > 0) {
			if (!Mark(cursor)) {
				return;
			}
			Result<Ebdb::PageInfo> info = core->store.ReadPageWithInfo(cursor, payload);
			EBDB_CHECK(info.IsOk() && info->type == Ebdb::PageType::overflow);
			if (!info.IsOk() || info->type != Ebdb::PageType::overflow) {
				return;
			}
			const std::size_t keyLength = ByteConverter::Get<uint16, ByteOrder::little>(payload, 0);
			const std::size_t chunk = ByteConverter::Get<uint32, ByteOrder::little>(payload, Ebdb::BTree::OverflowChunkLengthOffset(keyLength));
			EBDB_CHECK(chunk > 0 && chunk <= remaining);
			if (chunk == 0 || chunk > remaining) {
				return;
			}
			remaining -= chunk;
			if (remaining > 0) {
				cursor = Ebdb::BTree::ReadReference(
					std::span<const uint8>(payload).subspan(Ebdb::BTree::OverflowNextOffset(keyLength), Ebdb::BTree::ReferenceBytes)).address;
			}
		}
	}


public:
	inline explicit LivePageWalk(Ebdb::Core& coreObject) :
		core(&coreObject),
		payload(coreObject.config.segmentStore.pageSize)
	{
	}


	// Walks everything the committed state reaches.
	inline void Run() {
		Node(core->committedCatalogRoot.address, Ebdb::Detail::CatalogObjectId);
		Mark(core->committedUsageRoot);
	}


	// Live pages per segment, for the segments that hold any.
	inline const std::map<uint64, uint32>& Counts() const {
		return liveBySegment;
	}
};


// Checks what an open database holds, as recovery left it. The usage table must list each segment that holds a live page with exactly
// its live count, and no segment without one. The segment files on the file system must be the segments of the table plus the open one.
// The anchor files are not segments and are skipped.
inline void VerifyStorage(Database& database, IFileSystem& fileSystem) {
	Ebdb::Core& core = DatabaseTestAccess::CoreOf(database);
	LivePageWalk walk(core);
	walk.Run();

	std::set<uint64> expectedSegments;
	for (std::size_t index = 0; index < core.usageCount; index++) {
		const Ebdb::Storage::UsageEntry& entry = core.usageEntries[index];
		EBDB_CHECK(expectedSegments.insert(entry.segmentSequence).second);
		const std::map<uint64, uint32>::const_iterator live = walk.Counts().find(entry.segmentSequence);
		const uint32 liveCount = live == walk.Counts().end() ? 0U : live->second;
		EBDB_CHECK(liveCount == entry.liveCount);
	}
	for (const std::pair<const uint64, uint32>& segment : walk.Counts()) {
		EBDB_CHECK(segment.second == 0 || expectedSegments.contains(segment.first));
	}
	expectedSegments.insert(core.store.CurrentSegmentSequence());

	// The names are kept in objects: Text() views the name the object holds.
	const Ebdb::Storage::FileName firstAnchor = Ebdb::Storage::AnchorFileName(0);
	const Ebdb::Storage::FileName secondAnchor = Ebdb::Storage::AnchorFileName(1);
	std::set<uint64> listedSegments;
	DirectoryHandle handle;
	ResultStatus opened = fileSystem.OpenDirectory("", handle);
	EBDB_CHECK(opened == ResultStatus::ok);
	if (opened != ResultStatus::ok) {
		return;
	}
	while (true) {
		DirectoryEntry entry;
		std::array<char, Ebdb::Storage::FileNameCapacity + 4> name {};
		if (fileSystem.ReadDirectory(handle, entry, name) != ResultStatus::ok) {
			break;
		}
		const std::string listed(name.data());
		if (listed == firstAnchor.Text() || listed == secondAnchor.Text()) {
			continue;
		}
		const std::optional<uint64> sequence = Ebdb::Storage::ParseSegmentFileName(listed);
		EBDB_CHECK(sequence.has_value());
		if (sequence) {
			listedSegments.insert(*sequence);
		}
	}
	EBDB_CHECK(fileSystem.CloseDirectory(handle) == ResultStatus::ok);
	EBDB_CHECK(listedSegments == expectedSegments);
}


}  // namespace Ebdb::Test
