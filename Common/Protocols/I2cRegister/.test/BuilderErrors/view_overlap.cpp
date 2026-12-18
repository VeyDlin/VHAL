// expect: I2cRegisterView: two values overlap on the I2C map
#include <Protocols/I2cRegister/I2cRegisterView.h>


enum class Value : uint16 {
	wide = 1,
	narrow = 2
};


struct NoAdapter {
};


uint16 wideValue = 0;
uint8 narrowValue = 0;


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::wide>(Variable(&wideValue)).I2c(0x00)
		.Entry<Value::narrow>(Variable(&narrowValue)).I2c(0x01);
}>;


using View = I2cRegisterView<Map, NoAdapter>;


static_assert(sizeof(View) > 0);


int main() {
	return 0;
}
