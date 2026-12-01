// expect: RegisterMap: a range's literal does not fit the entry's type
#include <Utilities/Data/RegisterMap/RegisterMapDescription.h>


enum class Value : uint16 {
	level = 0x0020
};


using Map = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::level, uint8>().Range(0, 300);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
