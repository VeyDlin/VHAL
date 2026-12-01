// expect: RegisterMap: value ids are an enum class with a uint16 underlying type
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum Value : uint16 {
	setpoint = 0x0010
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::setpoint, uint16>();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
