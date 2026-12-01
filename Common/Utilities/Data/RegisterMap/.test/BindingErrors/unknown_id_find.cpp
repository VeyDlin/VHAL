// expect: RegisterMap: no value has this id
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	a = 1,
	missing = 2
};


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::a, uint16>();
}>;


constexpr auto Found = Desc::Find<Value::missing>();


int main() {
	return 0;
}
