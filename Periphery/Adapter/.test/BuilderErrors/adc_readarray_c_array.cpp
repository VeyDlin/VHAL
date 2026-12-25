// expect: a C array needs its count
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeAdc adc;
	uint16 buffer[4] = {};
	adc.ReadArray(buffer);
	return 0;
}
