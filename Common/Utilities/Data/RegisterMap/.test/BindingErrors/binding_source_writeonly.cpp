// expect: RegisterMap: a source takes no ReadOnly or WriteOnly step; the description gives the access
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
		.Source<Value::a>(Variable(&valueA)).WriteOnly();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
