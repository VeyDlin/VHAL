// expect: RegisterMap: value ids are an enum class with a uint16 underlying type
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<0x0010, uint16>();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
