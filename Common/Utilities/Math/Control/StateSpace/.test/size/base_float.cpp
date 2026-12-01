#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstring>


// The baseline of the float rows: the loop of the probes with the block replaced by the identity, so a row is the block's own cost.


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	for (std::size_t index = 0; index < length; index++) {
		float sample = static_cast<float>(data[index]) * (1.0f / 255.0f);
		float output = sample;
		uint32 bits = 0;
		std::memcpy(&bits, &output, sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
