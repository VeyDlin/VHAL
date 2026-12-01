// expect: RegisterMap: a write-only value cannot be read over Modbus
#include <Drivers/Interface/Modbus/ModbusRemote.h>


enum class Value : uint16 {
	key = 0x0011
};


struct NoClient {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::key, uint16>().Modbus(RegisterTable::Holding, 0x0010)
		.Edit([](auto& entry) {
			entry.access = RegisterAccess::Write;
		});
}>;


int main() {
	NoClient client{};
	ModbusRemote<Map, NoClient> remote(client);
	remote.Read<Value::key>();
	return 0;
}
