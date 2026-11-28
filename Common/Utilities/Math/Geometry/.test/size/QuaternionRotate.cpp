#include <Utilities/DataTypes.h>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <cstddef>

// The rotation of a vector by a quaternion, with the same input as the baseline. SIZE_SCALAR comes from the command line.


using SizeScalar = SIZE_SCALAR;


volatile SizeScalar sizeSink;


static SizeScalar ByteValue(const uint8* data, std::size_t length, std::size_t index) {
	return static_cast<SizeScalar>(data[index % length]);
}


uint64 SizeRun(const uint8* data, std::size_t length) {
	Quaternion<SizeScalar> attitude{
		ByteValue(data, length, 0),
		ByteValue(data, length, 1),
		ByteValue(data, length, 2),
		ByteValue(data, length, 3)
	};

	ColumnVector<3, SizeScalar> vector;
	vector.elements[0] = ByteValue(data, length, 4);
	vector.elements[1] = ByteValue(data, length, 5);
	vector.elements[2] = ByteValue(data, length, 6);

	ColumnVector<3, SizeScalar> rotated = attitude.Rotate(vector);
	sizeSink = rotated.elements[0] + rotated.elements[1] + rotated.elements[2];
	return 0;
}
