// expect: RegisterMap: the value has no I2C placement
#include <Protocols/I2cRegister/I2cRegisterRemote.h>


enum class Value : uint16 {
	local = 0x0011
};


struct NoBus {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::local, uint16>();
}>;


int main() {
	NoBus bus{};
	I2cRegisterRemote<Map, NoBus> remote(bus, 0x2A);
	remote.Read<Value::local>();
	return 0;
}
