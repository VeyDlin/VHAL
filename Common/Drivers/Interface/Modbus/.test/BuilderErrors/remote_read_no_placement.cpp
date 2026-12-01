// expect: RegisterMap: the value has no Modbus placement
#include <Drivers/Interface/Modbus/ModbusRemote.h>


enum class Value : uint16 {
	local = 0x0011
};


struct NoClient {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::local, uint16>();
}>;


int main() {
	NoClient client{};
	ModbusRemote<Map, NoClient> remote(client);
	remote.Read<Value::local>();
	return 0;
}
