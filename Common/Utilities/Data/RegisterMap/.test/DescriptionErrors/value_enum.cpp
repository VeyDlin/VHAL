// expect: RegisterMap: a value type is an integer, bool, or an array of them
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	mode = 1
};


enum class Mode : uint8 {
	off,
	on
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::mode, Mode>();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
