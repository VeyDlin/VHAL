#include <Utilities/DataTypes.h>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <cstddef>

// The product of two quaternions, with the same input as the baseline. SIZE_SCALAR comes from the command line.


using SizeScalar = SIZE_SCALAR;


volatile SizeScalar sizeSink;


static SizeScalar ByteValue(const uint8* data, std::size_t length, std::size_t index) {
	return static_cast<SizeScalar>(data[index % length]);
}


uint64 SizeRun(const uint8* data, std::size_t length) {
	Quaternion<SizeScalar> first{
		ByteValue(data, length, 0),
		ByteValue(data, length, 1),
		ByteValue(data, length, 2),
		ByteValue(data, length, 3)
	};
	Quaternion<SizeScalar> second{
		ByteValue(data, length, 4),
		ByteValue(data, length, 5),
		ByteValue(data, length, 6),
		ByteValue(data, length, 7)
	};

	Quaternion<SizeScalar> product = first * second;
	sizeSink = product.w + product.x + product.y + product.z;
	return 0;
}
