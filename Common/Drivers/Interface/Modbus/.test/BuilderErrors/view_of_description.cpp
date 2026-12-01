// expect: RegisterMap: the view needs a bound map
#include <Drivers/Interface/Modbus/ModbusView.h>


enum class Value : uint16 {
	setpoint = 0x0010
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>().Modbus(RegisterTable::Holding, 0x0010);
}>;


using View = ModbusView<Map>;


static_assert(View::entryCount == 1);


int main() {
	return 0;
}
