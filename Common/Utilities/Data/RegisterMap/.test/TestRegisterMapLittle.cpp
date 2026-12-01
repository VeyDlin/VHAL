#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <array>
#include <cstdio>


// The VUB bytes of a value are little-endian: the first byte is the least significant one (the VUB column of the design's table of
// byte orders). ReadBytes<little> of a value gives those bytes, and WriteBytes<little> takes them back. The expectations are written by hand.


enum class Id : uint16 {
	wide = 0x0010,
	block = 0x0020
};


uint32 wide = 0x12345678;
std::array<uint16, 2> block{ 0xABCD, 0x0102 };


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Id::wide>(Variable(&wide))
		.Entry<Id::block>(Variable(&block));
}>;


int main() {
	// The 32-bit value: the bytes are 78 56 34 12, and a part from byte 1 is 56 34.
	std::array<uint8, 4> wideBytes{};
	SimCheck(Map::ReadBytes<ByteOrder::little>(0x0010, 0, wideBytes) == ResultStatus::ok);
	SimCheck(wideBytes[0] == 0x78 && wideBytes[1] == 0x56 && wideBytes[2] == 0x34 && wideBytes[3] == 0x12);

	std::array<uint8, 2> part{};
	SimCheck(Map::ReadBytes<ByteOrder::little>(0x0010, 1, part) == ResultStatus::ok);
	SimCheck(part[0] == 0x56 && part[1] == 0x34);

	// The uint16[2] value: each element is little-endian, the first element first: CD AB, then 02 01.
	std::array<uint8, 4> blockBytes{};
	SimCheck(Map::ReadBytes<ByteOrder::little>(0x0020, 0, blockBytes) == ResultStatus::ok);
	SimCheck(blockBytes[0] == 0xCD && blockBytes[1] == 0xAB && blockBytes[2] == 0x02 && blockBytes[3] == 0x01);

	// A little-endian write of the 32-bit value stores 01 02 03 04 as 0x04030201.
	std::array<uint8, 4> written{ 0x01, 0x02, 0x03, 0x04 };
	SimCheck(Map::WriteBytes<ByteOrder::little>(0x0010, 0, written) == ResultStatus::ok);
	SimCheck(wide == 0x04030201);

	std::printf("register map little-endian bytes: %d failed checks\n", simFailures);
	return simFailures;
}
