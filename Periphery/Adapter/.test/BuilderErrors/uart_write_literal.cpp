// expect: WidthIsSpelledOut
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeUart uart;
	uart.Write(0x41);
	return 0;
}
