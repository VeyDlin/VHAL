// expect: RegisterMap: a read-only Modbus table cannot be written
#include <Drivers/Interface/Modbus/ModbusRemote.h>


enum class Value : uint16 {
	alarm = 0x0001
};


struct NoClient {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::alarm, bool>().Modbus(RegisterTable::Discrete, 0x0001);
}>;


int main() {
	NoClient client{};
	ModbusRemote<Map, NoClient> remote(client);
	remote.Write<Value::alarm>(true);
	return 0;
}
