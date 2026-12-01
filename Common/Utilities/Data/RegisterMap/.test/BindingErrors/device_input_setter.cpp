// expect: RegisterMap: input registers and discrete inputs cannot take a set function
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	a = 1
};


uint16 readA() {
	return 1;
}


ResultStatus writeA(uint16) {
	return ResultStatus::ok;
}


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a>(Computed(&readA, &writeA)).Modbus(RegisterTable::Input, 0x0000);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
