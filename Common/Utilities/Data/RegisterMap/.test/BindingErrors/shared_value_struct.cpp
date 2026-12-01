// expect: RegisterMap: a value type is an integer, bool, or an array of them
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	point = 1
};


struct Point {
	int16 x;
	int16 y;
};


Point point{};


using Description = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::point, Point>();
}>;


using Map = RegisterMapBinding<Description, +[] {
	return BindingBuilder<Description>()
		.Source<Value::point>(Variable(&point));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
