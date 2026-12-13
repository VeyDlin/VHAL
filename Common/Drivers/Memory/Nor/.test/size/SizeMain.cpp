#include <Utilities/DataTypes.h>
#include <cstddef>

// The entry point of every size program. Each program makes the same call on the same data, so the code of the program is what
// the difference from the baseline shows.


uint64 SizeRun(const uint8* data, std::size_t length);


static uint8 sizeData[32];


int main() {
	for (std::size_t index = 0; index < sizeof(sizeData); index++) {
		sizeData[index] = static_cast<uint8>(index * 7);
	}

	return static_cast<int>(SizeRun(sizeData, sizeof(sizeData)) & 0xFF);
}
