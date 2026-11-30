// expect: RegisterMap: two entries share one id
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	setpoint = 0x0010
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>()
		.Entry<Value::setpoint, uint8>();
}>;


static_assert(Map::count == 2);


int main() {
	return 0;
}
