#include <Utilities/DataTypes.h>
#include <cstddef>

// The baseline of a row: the same input and the same output as a probe, with no matrix operation between them. SIZE_N and
// SIZE_SCALAR come from the command line.


using SizeScalar = SIZE_SCALAR;


volatile SizeScalar sizeSink;


uint64 SizeRun(const uint8* data, std::size_t length) {
	SizeScalar total = SizeScalar{0};
	for (std::size_t index = 0; index < SIZE_N * SIZE_N; index++) {
		total += static_cast<SizeScalar>(data[index % length]);
	}

	sizeSink = total;
	return 0;
}
