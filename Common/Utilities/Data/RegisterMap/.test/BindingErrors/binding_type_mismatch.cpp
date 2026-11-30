// expect: RegisterMap: a source's value type differs from the entry's type
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	a = 1
};


uint8 valueA = 0;


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a, uint16>();
}>;


using Map = RegisterMapBinding<Desc, +[] {
	return BindingBuilder<Desc>()
		.Source<Value::a>(Variable(&valueA));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
