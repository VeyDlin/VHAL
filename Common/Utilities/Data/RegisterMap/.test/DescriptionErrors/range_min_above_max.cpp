// expect: RegisterMap: a range's minimum is above its maximum
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	rampMs = 0x0020
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::rampMs, uint16>().Range(500, 100);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
