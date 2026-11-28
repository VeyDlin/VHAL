#include <Utilities/DataTypes.h>
#include <System/System.h>
#include <cstddef>


// The program's entry: it calls the case's SizeRun on a buffer the compiler cannot see through, so no filter is folded at compile time.
// The buffer is the same in every program, so it costs the same and cancels in the difference with the baseline. System::Abort is defined
// here, because the size programs have no port.


uint64 SizeRun(const uint8* data, std::size_t length);


void System::Abort(const char*, const char*, uint32) {
	for (;;) {
	}
}


static uint8 sizeBuffer[64];


int main() {
	for (std::size_t index = 0; index < sizeof(sizeBuffer); index++) {
		sizeBuffer[index] = static_cast<uint8>(index * 37 + 11);
	}

	return static_cast<int>(SizeRun(sizeBuffer, sizeof(sizeBuffer)) & 0xFF);
}
