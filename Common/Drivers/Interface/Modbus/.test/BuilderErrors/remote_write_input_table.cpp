// expect: RegisterMap: a read-only Modbus table cannot be written
#include <Drivers/Interface/Modbus/ModbusRemote.h>


enum class Value : uint16 {
	level = 0x0011
};


struct NoClient {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::level, int16>().Modbus(RegisterTable::Input, 0x0011);
}>;


int main() {
	NoClient client{};
	ModbusRemote<Map, NoClient> remote(client);
	remote.Write<Value::level>(5);
	return 0;
}
