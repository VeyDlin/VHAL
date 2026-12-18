// expect: I2cRegisterView: with a one-byte address every placement and value end must stay at or below 0xFF
#include <Protocols/I2cRegister/I2cRegisterRemote.h>


enum class Value : uint16 {
	wide = 0x0011
};


struct NoBus {
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::wide, uint16>().I2c(0x0100);
}>;


int main() {
	NoBus bus{};
	I2cRegisterRemote<Map, NoBus> remote(bus, 0x2A);
	remote.Write<Value::wide>(5);
	return 0;
}
