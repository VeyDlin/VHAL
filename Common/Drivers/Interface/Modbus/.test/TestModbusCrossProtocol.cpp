#include <Drivers/Interface/Modbus/ModbusView.h>
#include "SimCheck.h"
#include <array>


// The Modbus registers of a value are the big-endian bytes of the value, cut into 2-byte registers: register j of a value is bytes 2j and
// 2j+1 of its ReadBytes<big> stream. The expectations below cut the stream by hand. The uint16[4] value is also written in part, and
// its bytes are checked against the stream it leaves.


enum class Id : uint16 {
	wide = 1,
	longValue = 2,
	block = 3,
	flag = 4
};


// The ids as ReadBytes takes them.
constexpr uint16 wideId = static_cast<uint16>(Id::wide);
constexpr uint16 longId = static_cast<uint16>(Id::longValue);
constexpr uint16 blockId = static_cast<uint16>(Id::block);
constexpr uint16 flagId = static_cast<uint16>(Id::flag);


uint32 wide = 0x12345678;
uint64 longValue = 0x0102030405060708;
std::array<uint16, 4> block{ 0x1111, 0x2222, 0x3333, 0x4444 };
bool flag = true;


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Id::wide>(Variable(&wide)).Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Id::longValue>(Variable(&longValue)).Modbus(RegisterTable::Holding, 0x0020)
		.Entry<Id::block>(Variable(&block)).Modbus(RegisterTable::Holding, 0x0030)
		.Entry<Id::flag>(Variable(&flag)).Modbus(RegisterTable::Coil, 0x0005);
}>;


using View = ModbusView<Map>;


// The register of a stream at index: its two bytes, most significant first, as the expectation reads them.
uint16 RegisterOf(const uint8* stream, std::size_t index) {
	return static_cast<uint16>((stream[2 * index] << 8) | stream[2 * index + 1]);
}


int main() {
	// The 32-bit value, two registers: the words of the view are the cut of its big-endian stream.
	std::array<uint8, 4> wideStream{};
	SIM_EXPECT(Map::ReadBytes<ByteOrder::big>(wideId, 0, wideStream) == ResultStatus::ok);
	std::array<uint16, 2> wideWords{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0010, wideWords) == ResultStatus::ok);
	SIM_EXPECT(wideWords[0] == RegisterOf(wideStream.data(), 0) && wideWords[1] == RegisterOf(wideStream.data(), 1));
	SIM_EXPECT(wideWords[0] == 0x1234 && wideWords[1] == 0x5678);

	// The 64-bit value, four registers, and a part of it from its second register.
	std::array<uint8, 8> longStream{};
	SIM_EXPECT(Map::ReadBytes<ByteOrder::big>(longId, 0, longStream) == ResultStatus::ok);
	std::array<uint16, 4> longWords{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0020, longWords) == ResultStatus::ok);
	for (std::size_t index = 0; index < 4; index++) {
		SIM_EXPECT(longWords[index] == RegisterOf(longStream.data(), index));
	}
	std::array<uint8, 4> partStream{};
	SIM_EXPECT(Map::ReadBytes<ByteOrder::big>(longId, 2, partStream) == ResultStatus::ok);
	std::array<uint16, 2> partWords{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0021, partWords) == ResultStatus::ok);
	SIM_EXPECT(partWords[0] == RegisterOf(partStream.data(), 0) && partWords[1] == RegisterOf(partStream.data(), 1));

	// The uint16[4] value: all four registers, then the two last registers as a part, against its stream.
	std::array<uint8, 8> blockStream{};
	SIM_EXPECT(Map::ReadBytes<ByteOrder::big>(blockId, 0, blockStream) == ResultStatus::ok);
	std::array<uint16, 4> blockWords{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0030, blockWords) == ResultStatus::ok);
	for (std::size_t index = 0; index < 4; index++) {
		SIM_EXPECT(blockWords[index] == RegisterOf(blockStream.data(), index));
	}
	std::array<uint16, 2> lastWords{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0032, lastWords) == ResultStatus::ok);
	SIM_EXPECT(lastWords[0] == 0x3333 && lastWords[1] == 0x4444);

	// A part write of the uint16[4] value: the two first registers are written, the two last keep their values. The stream after the
	// write is the one the words say, with the registers of the request (0xAAAA, 0xBBBB) and the rest unchanged.
	std::array<uint16, 2> part{ 0xAAAA, 0xBBBB };
	SIM_EXPECT(View::WriteWords(RegisterTable::Holding, 0x0030, part) == ResultStatus::ok);
	SIM_EXPECT(block[0] == 0xAAAA && block[1] == 0xBBBB && block[2] == 0x3333 && block[3] == 0x4444);
	SIM_EXPECT(Map::ReadBytes<ByteOrder::big>(blockId, 0, blockStream) == ResultStatus::ok);
	SIM_EXPECT(blockStream[0] == 0xAA && blockStream[1] == 0xAA && blockStream[2] == 0xBB && blockStream[3] == 0xBB);
	SIM_EXPECT(blockStream[4] == 0x33 && blockStream[5] == 0x33 && blockStream[6] == 0x44 && blockStream[7] == 0x44);

	// The coil that holds the bit is the first bit of its one-byte stream, and the bit read by the view is the same.
	std::array<uint8, 1> flagStream{};
	SIM_EXPECT(Map::ReadBytes<ByteOrder::big>(flagId, 0, flagStream) == ResultStatus::ok);
	SIM_EXPECT(flagStream[0] == 0x01);
	std::array<bool, 1> bit{};
	SIM_EXPECT(View::ReadBits(RegisterTable::Coil, 0x0005, bit) == ResultStatus::ok);
	SIM_EXPECT(bit[0] == (flagStream[0] == 0x01));

	return SimFinish("TestModbusCrossProtocol");
}
