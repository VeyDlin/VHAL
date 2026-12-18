// expect: I2cRegisterView: a value read in the interrupt cannot be fallible
#include <Protocols/I2cRegister/I2cRegisterView.h>


enum class Value : uint16 {
	sensor = 1
};


struct NoAdapter {
};


Result<uint16> ReadSensor() {
	return uint16{ 1 };
}


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::sensor>(Fallible(&ReadSensor)).I2c(0x00);
}>;


using View = I2cRegisterView<Map, NoAdapter>;


static_assert(sizeof(View) > 0);


int main() {
	return 0;
}
