// expect: AddressWidthIsSpelledOut
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeI2c i2c;
	i2c.Read<uint8>(0x68, 0x75);
	return 0;
}
