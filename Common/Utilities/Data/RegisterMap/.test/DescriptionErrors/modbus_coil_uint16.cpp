// expect: RegisterMap: a coil or discrete input is a bool or an array of bool
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	relay = 0x0000
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::relay, uint16>().Modbus(RegisterTable::Coil, 0x0000);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
