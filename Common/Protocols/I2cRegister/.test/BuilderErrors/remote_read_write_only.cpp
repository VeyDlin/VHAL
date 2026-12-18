// expect: RegisterMap: a write-only value cannot be read over I2C
#include <Protocols/I2cRegister/I2cRegisterRemote.h>


enum class Value : uint16 {
	key = 0x0011
};


struct NoBus {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::key, uint16>().I2c(0x10)
		.Edit([](auto& entry) {
			entry.access = RegisterAccess::Write;
		});
}>;


int main() {
	NoBus bus{};
	I2cRegisterRemote<Map, NoBus> remote(bus, 0x2A);
	remote.Read<Value::key>();
	return 0;
}
