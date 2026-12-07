// expect: a fallible value is read with TryGet
#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>


enum class Value : uint16 {
	sensor = 1
};


Result<uint16> ReadSensor() {
	return uint16{ 1 };
}


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Value::sensor>(Fallible(&ReadSensor));
}>;


int main() {
	return Map::Get<Value::sensor>();
}
