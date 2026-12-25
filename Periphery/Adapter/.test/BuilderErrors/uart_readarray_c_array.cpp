// expect: a C array needs its count
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeUart uart;
	uint8 buffer[64] = {};
	uart.ReadArray(buffer);
	return 0;
}
