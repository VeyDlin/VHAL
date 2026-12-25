// expect: a C array needs its count
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeI2c i2c;
	uint8 buffer[64] = {};
	i2c.ReadArray(0x50, uint8{0x10}, buffer);
	return 0;
}
