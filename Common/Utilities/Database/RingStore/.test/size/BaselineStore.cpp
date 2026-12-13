#include <Utilities/DataTypes.h>
#include "SizeFlash.h"
#include <cstddef>

// The baseline program: the same flash and the same entry, with no store. The cost of a program is the program minus this one.


uint64 SizeRun(const uint8* data, std::size_t length) {
	static SizeFlash flash;
	return static_cast<uint64>(data[0]) + length + flash.GetGeometry().eraseSize;
}
