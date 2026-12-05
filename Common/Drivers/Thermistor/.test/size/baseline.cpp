#include <Utilities/DataTypes.h>
#include <cstddef>


// The baseline program: the same entry with no thermistor code. The cost of a probe is the probe minus this program.


uint64 SizeRun(const uint8* data, std::size_t length) {
	return static_cast<uint64>(data[0]) + length;
}
