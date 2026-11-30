// expect: RegisterMap: a block runs past Modbus address 0xFFFF
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <array>


enum class Value : uint16 {
	block = 0x0001
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::block, std::array<uint16, 4>>().Modbus(RegisterTable::Holding, 0xFFFE);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
