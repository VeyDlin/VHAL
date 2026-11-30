// expect: RegisterMap: a value type is an integer, bool, or an array of them
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	point = 1
};


struct Point {
	int16 x;
	int16 y;
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::point, Point>();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
