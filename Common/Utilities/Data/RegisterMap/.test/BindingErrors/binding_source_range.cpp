// expect: RegisterMap: a source takes no range; put the Range step on the description
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	a = 1
};


uint16 valueA = 0;


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a, uint16>();
}>;


using Map = RegisterMapBinding<Desc, +[] {
	return BindingBuilder()
		.Source<Value::a>(Variable(&valueA)).Range(0, 100);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
