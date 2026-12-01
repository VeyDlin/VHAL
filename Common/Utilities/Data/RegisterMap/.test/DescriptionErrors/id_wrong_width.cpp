// expect: RegisterMap: value ids are an enum class with a uint16 underlying type
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Small : uint8 {
	first = 1
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Small::first, uint16>();
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
