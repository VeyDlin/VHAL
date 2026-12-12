// expect: RegisterMap: a write-only value needs a source with a set function
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	key = 1
};


uint16 ReadKey() {
	return 0;
}


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::key>(Computed(&ReadKey)).WriteOnly().Modbus(RegisterTable::Holding, 0x0010);
}>;


static_assert(Map::count == 1);


int main() {
	return 0;
}
