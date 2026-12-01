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


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a, uint16>().Modbus(RegisterTable::Input, 0x0000);
}>;


using Map = RegisterMapBinding<Desc, +[] {
	return BindingBuilder<Desc>()
		.Source<Value::a>(Computed(&readA, &writeA));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
