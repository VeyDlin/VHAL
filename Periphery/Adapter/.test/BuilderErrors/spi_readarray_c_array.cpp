// expect: a C array needs its count
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeSpi spi;
	uint8 buffer[64] = {};
	spi.ReadArray(buffer);
	return 0;
}
