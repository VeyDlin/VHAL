#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <cstdio>
#include <type_traits>


// The id lookup: IndexOf returns the declaration index, or the count for an id the map does not have. The expected results are a
// linear search over the ids of the map, with a seeded generator for the random ids. The index width is 8 bits up to 255 entries
// and 16 bits above.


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

	std::printf("register map lookup: %d failed checks\n", simFailures);
	return simFailures;
}
