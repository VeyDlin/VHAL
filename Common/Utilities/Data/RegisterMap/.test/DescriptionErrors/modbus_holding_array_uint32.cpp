// expect: RegisterMap: a register value is an integer of 2, 4 or 8 bytes, or an array of 16-bit integers
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <array>


enum class Value : uint16 {
	counts = 0x0010
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::counts, std::array<uint32, 2>>().Modbus(RegisterTable::Holding, 0x0010);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
