// expect: RegisterMap: a value runs past I2C address 0xFFFF
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	counter = 0x0001
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::counter, int32>().I2c(0xFFFE);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
