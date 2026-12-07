// expect: RegisterMap: an Atomic() value cannot have a fallible source
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	sensor = 1
};


Result<uint16> ReadSensor() {
	return uint16{ 1 };
}


using Desc = RegisterMapDescription<+[] {
	return RegisterMapBuilder()
		.Entry<Value::sensor, uint16>().Atomic();
}>;


using Map = RegisterMapBinding<Desc, +[] {
	return BindingBuilder()
		.Source<Value::sensor>(Fallible(&ReadSensor));
}>;


static_assert(Map::count == 1);
