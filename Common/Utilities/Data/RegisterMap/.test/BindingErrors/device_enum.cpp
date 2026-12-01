// expect: RegisterMap: a value type is an integer, bool, or an array of them
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	mode = 1
};


enum class Mode : uint8 {
	off,
	on
};


Mode mode = Mode::off;


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::mode>(Variable(&mode));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
