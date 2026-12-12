#include <Protocols/Modbus/ModbusView.h>
#include "SimCheck.h"
#include <array>


// The Modbus address API of a bound map. The expectations are written by hand from the rules of the byte stream and the checks of
// a write, not from the code under test.


uint16 narrow = 0x1234;
uint32 wide = 0x12345678;
uint64 long64 = 0x0102030405060708;
uint16 guarded = 7;
uint16 neighbour = 9;
uint32 reads = 0;


bool CheckNonZero(uint16 value) {
	return value != 0;
}


uint16 ReadCounted() {
	reads++;
	return 0x4001;
}


enum class Value : uint16 {
	narrow = 1,
	wide = 2,
	long64 = 3,
	guarded = 4,
	neighbour = 5,
	counted = 6
};


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::narrow>(Variable(&narrow)).Modbus(RegisterTable::Holding, 0x0010)
		.Entry<Value::wide>(Variable(&wide)).Modbus(RegisterTable::Holding, 0x0011)
		.Entry<Value::long64>(Variable(&long64)).Modbus(RegisterTable::Holding, 0x0020)
		.Entry<Value::guarded>(Variable(&guarded, &CheckNonZero)).Modbus(RegisterTable::Holding, 0x0030)
		.Entry<Value::neighbour>(Variable(&neighbour, &CheckNonZero)).Modbus(RegisterTable::Holding, 0x0031)
		.Entry<Value::counted>(Computed(&ReadCounted)).Modbus(RegisterTable::Input, 0x0040);
}>;


using View = ModbusView<Map>;


// Write-only entries: a coil and a holding register that a master may write and never read. The access is set with WriteOnly().
bool commandOn = false;
uint16 setpoint = 0;
uint32 commandReads = 0;


bool ReadCommand() {
	commandReads++;
	return true;
}


ResultStatus SetCommand(bool value) {
	commandOn = value;
	return ResultStatus::ok;
}


uint16 ReadSetpoint() {
	return setpoint;
}


ResultStatus SetSetpoint(uint16 value) {
	setpoint = value;
	return ResultStatus::ok;
}


enum class AccessValue : uint16 {
	command = 1,
	setpoint = 2
};


using AccessMap = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<AccessValue::command>(Computed(&ReadCommand, &SetCommand)).WriteOnly().Modbus(RegisterTable::Coil, 0x0000)
		.Entry<AccessValue::setpoint>(Computed(&ReadSetpoint, &SetSetpoint)).WriteOnly().Modbus(RegisterTable::Holding, 0x0010);
}>;


using AccessView = ModbusView<AccessMap>;


int main() {
	std::array<uint8, 6> six{};
	std::array<uint8, 8> eight{};
	std::array<uint8, 2> two{};
	std::array<uint8, 4> four{};

	// Reads of the holding table: a 16-bit entry, then a 32-bit entry that spans two registers, in one stream.
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0x0010, 6, six) == ResultStatus::ok);
	SIM_EXPECT(six[0] == 0x12 && six[1] == 0x34 && six[2] == 0x12 && six[3] == 0x34 && six[4] == 0x56 && six[5] == 0x78);

	// A 64-bit entry of four registers, read whole, then a part of it.
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0x0020, 8, eight) == ResultStatus::ok);
	SIM_EXPECT(eight[0] == 0x01 && eight[3] == 0x04 && eight[7] == 0x08);
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0x0021, 4, four) == ResultStatus::ok);
	SIM_EXPECT(four[0] == 0x03 && four[1] == 0x04 && four[2] == 0x05 && four[3] == 0x06);

	// A computed entry is read once per request, however many of its bytes the request takes.
	uint32 readsBefore = reads;
	SIM_EXPECT(View::ReadBytes(RegisterTable::Input, 0x0040, 2, two) == ResultStatus::ok);
	SIM_EXPECT(reads == readsBefore + 1);
	SIM_EXPECT(two[0] == 0x40 && two[1] == 0x01);

	// Refusals of a read: a register with no entry, a request past 0xFFFF, an odd byte count.
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0x0013, 2, two) == ResultStatus::badAddress);
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0xFFFF, 4, four) == ResultStatus::badAddress);
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0x0010, 3, two) == ResultStatus::invalidParameter);

	// A write of the 16-bit entry alone.
	std::array<uint8, 2> narrowBytes{ 0xAB, 0xCD };
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0010, narrowBytes) == ResultStatus::ok);
	SIM_EXPECT(narrow == 0xABCD);

	// A write across the 16-bit entry and the 32-bit entry: both are written.
	std::array<uint8, 6> across{ 0x11, 0x11, 0x22, 0x22, 0x33, 0x33 };
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0010, across) == ResultStatus::ok);
	SIM_EXPECT(narrow == 0x1111);
	SIM_EXPECT(wide == 0x22223333);

	// A write of part of a scalar is refused, and nothing changes.
	std::array<uint8, 2> partWide{ 0x55, 0x55 };
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0011, partWide) == ResultStatus::badAddress);
	SIM_EXPECT(wide == 0x22223333);

	// A rejected value in the second entry of the request writes nothing, not even the first entry.
	std::array<uint8, 4> rejected{ 0x00, 0x05, 0x00, 0x00 };
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0030, rejected) == ResultStatus::invalidData);
	SIM_EXPECT(guarded == 7);
	SIM_EXPECT(neighbour == 9);

	// A write to the input table, and a write to a register with no entry.
	SIM_EXPECT(View::WriteBytes(RegisterTable::Input, 0x0040, narrowBytes) == ResultStatus::accessError);
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0013, narrowBytes) == ResultStatus::badAddress);

	// A write of no bytes, no bits and no packed bits is refused with badAddress, as the neutral API refuses it.
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0010, std::span<const uint8>{}) == ResultStatus::badAddress);
	SIM_EXPECT(View::WriteBits(RegisterTable::Coil, 0x0000, std::span<const bool>{}) == ResultStatus::badAddress);
	SIM_EXPECT(View::WritePackedBits(RegisterTable::Coil, 0x0000, 0, std::span<const uint8>{}) == ResultStatus::badAddress);

	// Word form: a read of two registers, the 16-bit entry and the first word of the 32-bit entry.
	std::array<uint16, 2> words{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0010, words) == ResultStatus::ok);
	SIM_EXPECT(words[0] == 0x1111 && words[1] == 0x2222);

	// A word write of the 16-bit entry, then a write of three words across both entries.
	std::array<uint16, 1> oneWord{ 0xABCD };
	SIM_EXPECT(View::WriteWords(RegisterTable::Holding, 0x0010, oneWord) == ResultStatus::ok);
	SIM_EXPECT(narrow == 0xABCD);
	std::array<uint16, 3> threeWords{ 0x0102, 0x0304, 0x0506 };
	SIM_EXPECT(View::WriteWords(RegisterTable::Holding, 0x0010, threeWords) == ResultStatus::ok);
	SIM_EXPECT(narrow == 0x0102 && wide == 0x03040506);

	// A word write covering half of the 32-bit entry is refused, and nothing changes.
	std::array<uint16, 1> halfWide{ 0x0001 };
	SIM_EXPECT(View::WriteWords(RegisterTable::Holding, 0x0011, halfWide) == ResultStatus::badAddress);
	SIM_EXPECT(wide == 0x03040506);

	// The register bytes of a 32-bit and a 64-bit entry are their big-endian bytes, as the master reads them (written by hand).
	std::array<uint8, 4> wideBytes{};
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0x0011, 4, wideBytes) == ResultStatus::ok);
	SIM_EXPECT(wideBytes[0] == 0x03 && wideBytes[1] == 0x04 && wideBytes[2] == 0x05 && wideBytes[3] == 0x06);
	long64 = 0x0102030405060708;
	std::array<uint8, 8> longBytes{};
	SIM_EXPECT(View::ReadBytes(RegisterTable::Holding, 0x0020, 8, longBytes) == ResultStatus::ok);
	SIM_EXPECT(longBytes[0] == 0x01 && longBytes[1] == 0x02 && longBytes[2] == 0x03 && longBytes[3] == 0x04);
	SIM_EXPECT(longBytes[4] == 0x05 && longBytes[5] == 0x06 && longBytes[6] == 0x07 && longBytes[7] == 0x08);

	// A request of more than 125 words is refused before it is read or written.
	std::array<uint16, 126> tooMany{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0010, tooMany) == ResultStatus::invalidParameter);
	SIM_EXPECT(View::WriteWords(RegisterTable::Holding, 0x0010, tooMany) == ResultStatus::invalidParameter);

	// FC 10 writes at most 123 registers, so a write of 124 is refused before it is checked.
	std::array<uint16, 124> tooManyWrite{};
	SIM_EXPECT(View::WriteWords(RegisterTable::Holding, 0x0010, tooManyWrite) == ResultStatus::invalidParameter);

	// The limits themselves pass the count check: a read of 125 registers and a write of 123 are not invalidParameter. What the
	// map does with the addresses is not what this checks.
	std::array<uint16, 125> atReadLimit{};
	SIM_EXPECT(View::ReadWords(RegisterTable::Holding, 0x0010, atReadLimit) != ResultStatus::invalidParameter);
	std::array<uint16, 123> atWriteLimit{};
	SIM_EXPECT(View::WriteWords(RegisterTable::Holding, 0x0010, atWriteLimit) != ResultStatus::invalidParameter);

	// The byte read is for the register tables only: a coil or discrete read is notSupported, as the word read is.
	std::array<uint8, 2> coilBytes{};
	SIM_EXPECT(View::ReadBytes(RegisterTable::Coil, 0x0010, 2, coilBytes) == ResultStatus::notSupported);
	SIM_EXPECT(View::ReadBytes(RegisterTable::Discrete, 0x0010, 2, coilBytes) == ResultStatus::notSupported);

	// A write-only holding register is refused by a word read with accessError. The coil is write-only too: a bit read refuses it with
	// the same status, and its Get is not called.
	std::array<uint16, 1> writeOnlyWord{};
	SIM_EXPECT(AccessView::ReadWords(RegisterTable::Holding, 0x0010, writeOnlyWord) == ResultStatus::accessError);

	std::array<bool, 1> oneBit{};
	uint32 commandReadsBefore = commandReads;
	SIM_EXPECT(AccessView::ReadBits(RegisterTable::Coil, 0x0000, oneBit) == ResultStatus::accessError);
	SIM_EXPECT(commandReads == commandReadsBefore);

	std::array<uint8, 1> onePacked{ 0xFF };
	SIM_EXPECT(AccessView::ReadPackedBits(RegisterTable::Coil, 0x0000, 1, onePacked) == ResultStatus::accessError);
	SIM_EXPECT(commandReads == commandReadsBefore);

	// The write of a write-only entry still goes through, and reads of it stay refused.
	std::array<uint8, 1> writeCoil{ 0x01 };
	SIM_EXPECT(AccessView::WritePackedBits(RegisterTable::Coil, 0x0000, 1, writeCoil) == ResultStatus::ok);
	SIM_EXPECT(commandOn);
	SIM_EXPECT(AccessView::ReadPackedBits(RegisterTable::Coil, 0x0000, 1, onePacked) == ResultStatus::accessError);
	SIM_EXPECT(commandReads == commandReadsBefore);

	// A holding write-only register takes a master's write, and its word read is still refused; the stored value is the one written.
	std::array<uint16, 1> setpointWord{ 0x0042 };
	SIM_EXPECT(AccessView::WriteWords(RegisterTable::Holding, 0x0010, setpointWord) == ResultStatus::ok);
	SIM_EXPECT(setpoint == 0x0042);
	SIM_EXPECT(AccessView::ReadWords(RegisterTable::Holding, 0x0010, writeOnlyWord) == ResultStatus::accessError);

	return SimFinish("TestModbusView");
}
