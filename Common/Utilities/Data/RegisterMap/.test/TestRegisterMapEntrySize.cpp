#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include "SimCheck.h"
#include <cstdio>


// The steps of an entry that are absent take no bytes. The entry is access (one byte) and the steps that are present: a range is two
// 16-bit elements (four bytes, at offset 2), a Modbus placement is a table byte and a 16-bit address (four bytes, at offset 2), and an
// atomic step is empty. The sizes are worked out from those layouts by hand.


enum class Id : uint16 {
	plain = 1,
	ranged = 2,
	placed = 3,
	everything = 4
};


// The bare entry: the access only.
static_assert(sizeof(RegisterMapEntry<Id::plain, uint16>) == 1);

// One step present: the access, then the range or the placement at offset 2.
static_assert(sizeof(RegisterMapEntry<Id::ranged, uint16, RegisterMapNoSource, RegisterMapRange<uint16>>) == 6);
static_assert(sizeof(RegisterMapEntry<Id::placed, uint16, RegisterMapNoSource, RegisterMapNoRange, RegisterMapModbus>) == 6);

// The atomic step is empty, present or not.
static_assert(sizeof(RegisterMapEntry<Id::plain, uint16, RegisterMapNoSource, RegisterMapNoRange, RegisterMapNoModbus, RegisterMapAtomic>) == 1);

// Every step present: the access, the range at 2, the placement at 6.
static_assert(sizeof(RegisterMapEntry<Id::everything, uint16, RegisterMapNoSource, RegisterMapRange<uint16>, RegisterMapModbus, RegisterMapAtomic>) == 10);

// The steps of a description built with the builder take the same sizes as the entries above.
using Described = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Id::plain, uint16>()
		.Entry<Id::ranged, uint16>().Range(1, 2)
		.Entry<Id::placed, uint16>().Modbus(RegisterTable::Holding, 0x0010);
}>;

static_assert(sizeof(Described::EntryOf<Id::plain>) == 1);
static_assert(sizeof(Described::EntryOf<Id::ranged>) == 6);
static_assert(sizeof(Described::EntryOf<Id::placed>) == 6);


int main() {
	SimCheck(Described::Find<Id::ranged>().range.min == 1);
	SimCheck(Described::Find<Id::placed>().modbus.address == 0x0010);
	SimCheck(!Described::Find<Id::plain>().modbus.hasModbus);
	std::printf("register map entry size: %d failed checks\n", simFailures);
	return simFailures;
}
