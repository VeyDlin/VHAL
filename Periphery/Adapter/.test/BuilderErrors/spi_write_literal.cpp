// expect: WidthIsSpelledOut
// one error
#include "../FakeBusAdapters.h"


int main() {
	FakeSpi spi;
	spi.Write(0x41);
	return 0;
}
