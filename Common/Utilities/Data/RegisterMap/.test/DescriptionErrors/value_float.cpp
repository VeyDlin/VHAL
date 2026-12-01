// expect: RegisterMap: a value type is an integer, bool, or an array of them
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	ratio = 1
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::ratio, float>();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
