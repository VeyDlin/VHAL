// expect: RegisterMap: two sources are bound to one id
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	a = 1
};


uint16 valueA = 0;
uint16 valueB = 0;


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a, uint16>();
}>;


using Map = RegisterMapBinding<Desc, +[] {
	return BindingBuilder<Desc>()
		.Source<Value::a>(Variable(&valueA))
		.Source<Value::a>(Variable(&valueB));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
