// expect: I2cRegisterView: AddressWidth is 1 or 2
#include <Protocols/I2cRegister/I2cRegisterView.h>


enum class Value : uint16 {
	flag = 1
};


struct NoAdapter {
};


uint8 flagValue = 0;


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::flag>(Variable(&flagValue)).I2c(0x00);
}>;


using View = I2cRegisterView<Map, NoAdapter, ByteOrder::big, 3>;


static_assert(sizeof(View) > 0);


int main() {
	return 0;
}
