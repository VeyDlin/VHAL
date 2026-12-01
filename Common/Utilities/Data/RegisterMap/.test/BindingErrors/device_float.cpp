// expect: RegisterMap: a value type is an integer, bool, or an array of them
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	ratio = 1
};


float ratio = 0.5f;


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::ratio>(Variable(&ratio));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
