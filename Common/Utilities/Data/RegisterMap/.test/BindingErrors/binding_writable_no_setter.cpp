// expect: RegisterMap: a writable value needs a source with a set function
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	a = 1
};


uint16 readA() {
	return 1;
}


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a, uint16>();
}>;


using Map = RegisterMapBinding<Desc, +[] {
	return BindingBuilder<Desc>()
		.Source<Value::a>(Computed(&readA));
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
