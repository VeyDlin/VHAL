// expect: RegisterMap: a read-only value cannot be written over Modbus
#include <Drivers/Interface/Modbus/ModbusRemote.h>


enum class Value : uint16 {
	temperature = 0x0011
};


struct NoClient {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::temperature, int16>().ReadOnly().Modbus(RegisterTable::Holding, 0x0011);
}>;


int main() {
	NoClient client{};
	ModbusRemote<Map, NoClient> remote(client);
	remote.Write<Value::temperature>(5);
	return 0;
}
