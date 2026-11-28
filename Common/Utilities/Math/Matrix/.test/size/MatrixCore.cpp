#include <Utilities/DataTypes.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <cstddef>

// The matrix core of one size: the product, the transpose, the sum, the difference, the scalar product and the identity of two square
// matrices. SIZE_N and SIZE_SCALAR come from the command line.


using SizeScalar = SIZE_SCALAR;


volatile SizeScalar sizeSink;


uint64 SizeRun(const uint8* data, std::size_t length) {
	Matrix<SIZE_N, SIZE_N, SizeScalar> first;
	Matrix<SIZE_N, SIZE_N, SizeScalar> second;
	for (std::size_t index = 0; index < SIZE_N * SIZE_N; index++) {
		first.elements[index] = static_cast<SizeScalar>(data[index % length]);
		second.elements[index] = static_cast<SizeScalar>(data[(index + 1) % length]);
	}

	Matrix<SIZE_N, SIZE_N, SizeScalar> result = first * second + first.Transposed() * static_cast<SizeScalar>(0.5);
	result = result - second;
	result = result + Matrix<SIZE_N, SIZE_N, SizeScalar>::Identity() * static_cast<SizeScalar>(2);

	SizeScalar total = SizeScalar{0};
	for (std::size_t index = 0; index < SIZE_N * SIZE_N; index++) {
		total += result.elements[index];
	}

	sizeSink = total;
	return 0;
}
