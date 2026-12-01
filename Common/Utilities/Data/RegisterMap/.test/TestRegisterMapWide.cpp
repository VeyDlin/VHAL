#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <cstdio>
#include <type_traits>
#include <utility>


// The lookup at the width boundary: 256 entries, so the index is 16 bits, not 8. The ids are sparse and descending in the declaration
// order. The expected indexes are the declaration indexes, and the absent ids are ones the map does not have. The entries are built in
// one expansion over an index sequence, so no step of the build nests the one before it.


constexpr std::size_t EntryCount = 256;


enum class Wide : uint16 {
};


uint8 values[EntryCount] = {};


using WideSource = decltype(Variable(&values[0]));


// The id of the entry at the declaration index: 0xFFFE less 255 for each index, so the ids are sparse and fall as the index rises.
constexpr uint16 IdOf(std::size_t index) {
	return static_cast<uint16>(0xFFFE - index * 255);
}


// The entry at the declaration index: its id, a uint8 value, and the source of the value at the same index.
template<std::size_t Index>
constexpr RegisterMapEntry<static_cast<Wide>(IdOf(Index)), uint8, WideSource> WideEntry() {
	RegisterMapEntry<static_cast<Wide>(IdOf(Index)), uint8, WideSource> entry{};
	entry.source = Variable(&values[Index]);
	return entry;
}


// The chain of all the entries, in declaration order, from one pack expansion.
template<std::size_t... Indexes>
constexpr RegisterMapChain<decltype(WideEntry<Indexes>())...> WideChain(std::index_sequence<Indexes...>) {
	return RegisterMapChain<decltype(WideEntry<Indexes>())...>{ RegisterMapListOf(WideEntry<Indexes>()...) };
}


using Map = RegisterMap<+[] {
	return WideChain(std::make_index_sequence<EntryCount>{});
}>;


static_assert(Map::count == EntryCount);
static_assert(std::is_same_v<Map::IndexType, uint16>);


int main() {
	// The first, a middle, and the last (the 256th) entry, by their declaration indexes.
	SimCheck(Map::IndexOf(IdOf(0)) == 0);
	SimCheck(Map::IndexOf(IdOf(128)) == 128);
	SimCheck(Map::IndexOf(IdOf(255)) == 255);

	// Ids the map does not have give the count: one below the first id, and the all-ones id.
	SimCheck(Map::IndexOf(0x0001) == Map::count);
	SimCheck(Map::IndexOf(0xFFFF) == Map::count);

	// The last entry is reached through the table: a value written to it is read back by its id.
	values[EntryCount - 1] = 0x5A;
	std::array<uint8, 1> out{};
	SimCheck(Map::ReadBytes<ByteOrder::big>(IdOf(EntryCount - 1), 0, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x5A);

	std::printf("register map wide lookup: %d failed checks\n", simFailures);
	return simFailures;
}
