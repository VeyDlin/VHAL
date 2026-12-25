// expect: AddressWidthIsSpelledOut
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeI2c i2c;
	i2c.Write(0x50, 0x10, uint8{0x55});
	return 0;
}
