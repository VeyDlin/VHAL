#include <Utilities/DataTypes.h>
#include <cstddef>

// The entry of the size programs: a buffer the compiler cannot see through, so the detection is not folded at compile time.
// The buffer is the same in every program, so it costs the same and cancels in the difference between a probe and the baseline.


uint64 SizeRun(const uint8* data, std::size_t length);


static uint8 sizeBuffer[32];


int main() {
	for (std::size_t index = 0; index < sizeof(sizeBuffer); index++) {
		sizeBuffer[index] = static_cast<uint8>(index * 7);
	}

	return static_cast<int>(SizeRun(sizeBuffer, sizeof(sizeBuffer)) & 0xFF);
}
