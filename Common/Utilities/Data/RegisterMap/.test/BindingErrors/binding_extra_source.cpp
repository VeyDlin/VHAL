// expect: RegisterMap: a source is bound to an id the description does not have
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	a = 1,
	b = 2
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
		.Source<Value::b>(Variable(&valueB));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
