#include <Utilities/DataTypes.h>
#include <cstddef>
#include <cstring>


// The baseline of the double rows: the loop of ss4_double.cpp with the block replaced by the identity.


uint64 SizeRun(const uint8* data, std::size_t length) {
	uint64 checksum = 0;
	for (std::size_t index = 0; index < length; index++) {
		double sample = static_cast<double>(data[index]) * (1.0 / 255.0);
		double output = sample;
		uint64 bits = 0;
		std::memcpy(&bits, &output, sizeof(bits));
		checksum += bits;
	}

	return checksum;
}
