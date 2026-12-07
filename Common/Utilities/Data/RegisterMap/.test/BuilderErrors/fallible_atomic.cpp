// expect: RegisterMap: an Atomic() value cannot have a fallible source
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	sensor = 1
};


Result<uint16> ReadSensor() {
	return uint16{ 1 };
}


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::sensor>(Fallible(&ReadSensor)).Atomic();
}>;


static_assert(Map::count == 1);
