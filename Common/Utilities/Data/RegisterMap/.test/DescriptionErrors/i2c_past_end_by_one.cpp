// expect: RegisterMap: a value runs past I2C address 0xFFFF
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	counter = 0x0001
};


// An int32 at 0xFFFD has its last byte at 0x10000, one past the edge; 0xFFFC is the last address that fits.
using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::counter, int32>().I2c(0xFFFD);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
