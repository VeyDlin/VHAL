// expect: RegisterMap: a value has no source
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	a = 1,
	b = 2
};


uint16 valueA = 0;


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a, uint16>()
		.Entry<Value::b, uint16>();
}>;


using Map = RegisterMapBinding<Desc, +[] {
	return BindingBuilder<Desc>()
		.Source<Value::a>(Variable(&valueA));
}>;


static_assert(Map::count == 2);


int main() {
	return 0;
}
