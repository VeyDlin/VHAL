// expect: RegisterMap: a value type is an integer, bool, or an array of them
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>
#include <array>


enum class Value : uint16 {
	samples = 1
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::samples, std::array<float, 2>>();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
