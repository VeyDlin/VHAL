#include <Utilities/DataTypes.h>
#include <System/System.h>
#include <cstddef>


// The program's entry for the size probes of the control blocks (ADRC, super-twisting, Smith, state space): it calls the probe's SizeRun
// on a buffer the compiler cannot see through, so the block is not folded at compile time. The buffer is the same in every program, so it
// cancels in the difference with the baseline. System::Abort is defined here, because the size programs have no port.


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
