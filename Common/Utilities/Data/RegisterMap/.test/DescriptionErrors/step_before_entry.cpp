// expect: RegisterMap: a step follows an entry: start one with Entry<Id, Type>()
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.ReadOnly();
}>;


static_assert(Map::count == 0);


int main() {
	return 0;
}
