#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <cstdio>
#include <type_traits>
#include <utility>


// The id lookup: IndexOf returns the declaration index, or the count for an id the map does not have. The expected results are a
// linear search over the ids of the map, with a seeded generator for the random ids. The index width is 8 bits up to 255 entries
// and 16 bits above. The sweep runs on a 7-entry map, a 255-entry map (the largest 8-bit count) and a 256-entry map (the smallest
// 16-bit count).


uint16 setpoint = 0;
uint16 other = 0;


enum class Value : uint16 {
	first = 0x0010,
	second = 0x0011,
	third = 0x0200,
	fourth = 0x0201,
	fifth = 0x8000,
	sixth = 0xFFF1,
	seventh = 0xFFFF
};


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::first>(Variable(&setpoint))
		.Entry<Value::second>(Variable(&other))
		.Entry<Value::third>(Variable(&setpoint))
		.Entry<Value::fourth>(Variable(&other))
		.Entry<Value::fifth>(Variable(&setpoint))
		.Entry<Value::sixth>(Variable(&other))
		.Entry<Value::seventh>(Variable(&setpoint));
}>;


static_assert(std::is_same_v<RegisterMapIndexOf<255>, uint8>);
static_assert(std::is_same_v<RegisterMapIndexOf<256>, uint16>);
static_assert(Map::count == 7);


// The ids of the map, in declaration order.
constexpr uint16 Ids[7] = { 0x0010, 0x0011, 0x0200, 0x0201, 0x8000, 0xFFF1, 0xFFFF };


std::size_t LinearIndexOf(uint16 id) {
	for (std::size_t index = 0; index < 7; index++) {
		if (Ids[index] == id) {
			return index;
		}
	}
	return 7;
}


// A map of Count entries, with the ids 0x0100 plus 3 for each index, and a uint8 value of each at its index. The entries are one
// expansion over an index sequence, as the wide test builds its map.
template<std::size_t Count>
struct LookupFixture {
	enum class Id : uint16 {
	};

	inline static uint8 values[Count] = {};
	using Source = decltype(Variable(&values[0]));

	static constexpr uint16 IdOf(std::size_t index) {
		return static_cast<uint16>(0x0100 + index * 3);
	}

	template<std::size_t Index>
	static constexpr RegisterMapEntry<static_cast<Id>(IdOf(Index)), uint8, Source> EntryAt() {
		RegisterMapEntry<static_cast<Id>(IdOf(Index)), uint8, Source> entry{};
		entry.source = Variable(&values[Index]);
		return entry;
	}

	template<std::size_t... Indexes>
	static constexpr RegisterMapChain<decltype(EntryAt<Indexes>())...> ChainOf(std::index_sequence<Indexes...>) {
		return RegisterMapChain<decltype(EntryAt<Indexes>())...>{ RegisterMapListOf(EntryAt<Indexes>()...) };
	}

	static constexpr auto Chain() {
		return ChainOf(std::make_index_sequence<Count>{});
	}
};


using Map255 = RegisterMap<+[] {
	return LookupFixture<255>::Chain();
}>;


using Map256 = RegisterMap<+[] {
	return LookupFixture<256>::Chain();
}>;


static_assert(Map255::count == 255);
static_assert(std::is_same_v<Map255::IndexType, uint8>);
static_assert(Map256::count == 256);
static_assert(std::is_same_v<Map256::IndexType, uint16>);


// The declaration index of id in a fixture of Count entries, or Count when the fixture has no such id.
template<std::size_t Count>
std::size_t LinearFixtureIndexOf(uint16 id) {
	for (std::size_t index = 0; index < Count; index++) {
		if (LookupFixture<Count>::IdOf(index) == id) {
			return index;
		}
	}
	return Count;
}


// 100 000 seeded ids against the linear search. Every second id is an id of the fixture, so the hits are checked as well as the misses.
template<typename Map, std::size_t Count>
std::size_t SweepFixture(uint32 seed) {
	std::size_t mismatches = 0;
	for (std::size_t round = 0; round < 100000; round++) {
		seed = seed * 1103515245U + 12345U;
		uint16 id = static_cast<uint16>(seed >> 16);
		if (round % 2 == 1) {
			id = LookupFixture<Count>::IdOf((seed >> 8) % Count);
		}
		if (Map::IndexOf(id) != LinearFixtureIndexOf<Count>(id)) {
			mismatches++;
		}
	}
	return mismatches;
}


int main() {
	// Each id of the map gives its declaration index, and its neighbours give the count.
	for (std::size_t index = 0; index < 7; index++) {
		SimCheck(Map::IndexOf(Ids[index]) == index);
		SimCheck(Map::IndexOf(static_cast<uint16>(Ids[index] + 1)) == LinearIndexOf(static_cast<uint16>(Ids[index] + 1)));
		SimCheck(Map::IndexOf(static_cast<uint16>(Ids[index] - 1)) == LinearIndexOf(static_cast<uint16>(Ids[index] - 1)));
	}

	// A seeded generator: 100 000 random ids, each compared with the linear search.
	uint32 seed = 12345;
	std::size_t mismatches = 0;
	for (std::size_t round = 0; round < 100000; round++) {
		seed = seed * 1103515245U + 12345U;
		uint16 id = static_cast<uint16>(seed >> 16);
		if (Map::IndexOf(id) != LinearIndexOf(id)) {
			mismatches++;
		}
	}
	SimCheck(mismatches == 0);

	// The 8-bit map: its last entry, and the absent id just past it, which gives the count 255 that still fits uint8.
	SimCheck(Map255::IndexOf(LookupFixture<255>::IdOf(0)) == 0);
	SimCheck(Map255::IndexOf(LookupFixture<255>::IdOf(254)) == 254);
	SimCheck(Map255::IndexOf(LookupFixture<255>::IdOf(255)) == 255);
	std::size_t sweep255 = SweepFixture<Map255, 255>(54321);
	SimCheck(sweep255 == 0);

	// The 16-bit map: its last entry, and the absent id just past it.
	SimCheck(Map256::IndexOf(LookupFixture<256>::IdOf(255)) == 255);
	SimCheck(Map256::IndexOf(LookupFixture<256>::IdOf(256)) == 256);
	std::size_t sweep256 = SweepFixture<Map256, 256>(98765);
	SimCheck(sweep256 == 0);

	std::printf("register map lookup: %d failed checks\n", simFailures);
	return simFailures;
}
