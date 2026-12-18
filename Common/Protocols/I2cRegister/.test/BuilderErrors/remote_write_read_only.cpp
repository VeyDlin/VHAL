// expect: RegisterMap: a read-only value cannot be written over I2C
#include <Protocols/I2cRegister/I2cRegisterRemote.h>


enum class Value : uint16 {
	temperature = 0x0011
};


struct NoBus {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::temperature, int16>().ReadOnly().I2c(0x11);
}>;


int main() {
	NoBus bus{};
	I2cRegisterRemote<Map, NoBus> remote(bus, 0x2A);
	remote.Write<Value::temperature>(5);
	return 0;
}
