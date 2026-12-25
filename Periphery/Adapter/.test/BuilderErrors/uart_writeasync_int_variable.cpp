// expect: WidthIsSpelledOut
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeUart uart;
	int value = 3;
	uart.WriteAsync(value);
	return 0;
}
