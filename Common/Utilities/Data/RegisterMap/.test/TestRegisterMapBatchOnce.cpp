#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>


// A batch's record is a whole value, and its check runs once, in the check pass: the write pass stores the checked value and runs no
// check again. A part of an array is refused with badAddress, before any write, so the batch reads no source for a merge. The
// expectations are hand-written.


using Words = std::array<uint16, 2>;


Words words{ 1, 2 };
uint32 checks = 0;
uint32 reads = 0;


bool CheckWords(Words value) {
	checks++;
	return value[0] != 0xFFFF;
}


Words ReadWords() {
	reads++;
	return words;
}


ResultStatus SetWords(Words value) {
	words = value;
	return ResultStatus::ok;
}


enum class Value : uint16 {
	words = 0x0010
};


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::words>(Computed(&ReadWords, &SetWords, &CheckWords)).Modbus(RegisterTable::Holding, 0x0010);
}>;


int main() {
	// A whole record is checked once and written once.
	std::array<uint8, 4> whole{ 0x00, 0x07, 0x00, 0x08 };
	std::array<ByteRecord, 1> one{ ByteRecord{ 0x0010, 0, whole } };
	checks = 0;
	SimCheck(Map::WriteBatch<ByteOrder::big>(one) == ResultStatus::ok);
	SimCheck(checks == 1);
	SimCheck(words[0] == 0x0007 && words[1] == 0x0008);

	// A part of an array is refused with badAddress, and the source is not read for it.
	std::array<uint8, 2> part{ 0x00, 0x09 };
	std::array<ByteRecord, 1> partial{ ByteRecord{ 0x0010, 2, part } };
	uint32 readsBefore = reads;
	SimCheck(Map::WriteBatch<ByteOrder::big>(partial) == ResultStatus::badAddress);
	SimCheck(reads == readsBefore);
	SimCheck(words[0] == 0x0007 && words[1] == 0x0008);

	std::printf("register map batch once: %d failed checks\n", simFailures);
	return simFailures;
}
