// expect: WidthIsSpelledOut
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeI2c i2c;
	i2c.Write(0x50, uint8{0x10}, 0x55);
	return 0;
}
