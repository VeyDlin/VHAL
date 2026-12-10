#pragma once
#include <Utilities/Database/Config.h>
#include <Utilities/Database/Database.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>


// Helpers shared by the database tests: a small geometry, byte and text conversion, a seeded random source that gives the same
// sequence on every platform, random keys and values, and a full read of one tree through a cursor.


namespace EBDB::Test {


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


}  // namespace EBDB::Test
