#include <Drivers/Interface/Modbus/ModbusView.h>
#include "SimCheck.h"
#include <array>


// A write of a request is checked once per entry, and a part of an array entry is merged with the entry's current value once. The
// check pass keeps the merged value, and the write pass stores that value: the source is not read again. The source here returns a new
// value on every read, so a second read would store a value the check never saw. The expectations are written by hand.


using Words = std::array<uint16, 4>;


uint16 turnA = 0;
uint16 turnB = 0;
uint32 getsA = 0;
uint32 getsB = 0;
uint32 checksA = 0;
uint32 checksB = 0;
Words checkedA{};
Words checkedB{};
Words storedA{};
Words storedB{};


Words ReadA() {
	getsA++;
	turnA++;
	return Words{ turnA, turnA, turnA, turnA };
}


Words ReadB() {
	getsB++;
	turnB++;
	return Words{ turnB, turnB, turnB, turnB };
}


bool CheckA(Words value) {
	checksA++;
	checkedA = value;
	return true;
}


bool CheckB(Words value) {
	checksB++;
	checkedB = value;
	return true;
}


ResultStatus SetA(Words value) {
	storedA = value;
	return ResultStatus::ok;
}


ResultStatus SetB(Words value) {
	storedB = value;
	return ResultStatus::ok;
}


enum class Value : uint16 {
	first = 1,
	second = 2
};


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::first>(Computed(&ReadA, &SetA, &CheckA)).Modbus(RegisterTable::Holding, 0x0050)
		.Entry<Value::second>(Computed(&ReadB, &SetB, &CheckB)).Modbus(RegisterTable::Holding, 0x0054);
}>;


using View = ModbusView<Map>;


int main() {
	// A request of four registers from 0x0052 takes the last two registers of the first entry and the first two of the second. Each of
	// the two entries is partial, so each is read once, in the check pass, and checked once.
	std::array<uint8, 8> request{ 0x11, 0x11, 0x22, 0x22, 0x33, 0x33, 0x44, 0x44 };
	uint32 getsBefore = getsA + getsB;
	uint32 checksBefore = checksA + checksB;
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0052, request) == ResultStatus::ok);
	SIM_EXPECT(getsA + getsB == getsBefore + 2);
	SIM_EXPECT(checksA + checksB == checksBefore + 2);

	// The value stored is the value that was checked, the part from the request and the rest from the one read.
	SIM_EXPECT(storedA == checkedA);
	SIM_EXPECT(storedB == checkedB);
	SIM_EXPECT(storedA[2] == 0x1111 && storedA[3] == 0x2222);
	SIM_EXPECT(storedB[0] == 0x3333 && storedB[1] == 0x4444);

	// A request of the whole first entry is not read: it is the request's own value, and it is checked once.
	std::array<uint8, 8> whole{ 0x00, 0x01, 0x00, 0x02, 0x00, 0x03, 0x00, 0x04 };
	uint32 getsWhole = getsA;
	checksA = 0;
	SIM_EXPECT(View::WriteBytes(RegisterTable::Holding, 0x0050, whole) == ResultStatus::ok);
	SIM_EXPECT(getsA == getsWhole);
	SIM_EXPECT(checksA == 1);
	SIM_EXPECT(storedA[0] == 1 && storedA[1] == 2 && storedA[2] == 3 && storedA[3] == 4);

	return SimFinish("TestModbusViewMerge");
}
