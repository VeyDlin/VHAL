#include <Utilities/DataTypes.h>
#include <cstddef>

// The baseline of a row: the same input and the same output as a probe, with no quaternion operation between them. SIZE_SCALAR comes
// from the command line.


using SizeScalar = SIZE_SCALAR;


volatile SizeScalar sizeSink;


static SizeScalar ByteValue(const uint8* data, std::size_t length, std::size_t index) {
	return static_cast<SizeScalar>(data[index % length]);
}


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeScalar total = SizeScalar{0};
	for (std::size_t index = 0; index < 8; index++) {
		total += ByteValue(data, length, index);
	}

	sizeSink = total;
	return 0;
}
