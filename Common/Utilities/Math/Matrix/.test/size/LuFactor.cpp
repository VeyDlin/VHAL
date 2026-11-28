#include <Utilities/DataTypes.h>
#include <Utilities/Math/Matrix/Lu.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>

// The LU factor and the inverse of one size, with the status of the factor. SIZE_N and SIZE_SCALAR come from the command line.


using SizeScalar = SIZE_SCALAR;


volatile SizeScalar sizeSink;


uint64 SizeRun(const uint8* data, std::size_t length) {
	Matrix<SIZE_N, SIZE_N, SizeScalar> system;
	for (std::size_t index = 0; index < SIZE_N * SIZE_N; index++) {
		system.elements[index] = static_cast<SizeScalar>(data[index % length]);
	}

	SizeScalar total = SizeScalar{0};
	Result<LuDecomposition<SIZE_N, SizeScalar>, ResultStatus> factored = LuDecomposition<SIZE_N, SizeScalar>::Factor(system);
	if (factored.IsOk()) {
		Matrix<SIZE_N, SIZE_N, SizeScalar> inverse = factored.Value().Inverse();
		for (std::size_t index = 0; index < SIZE_N * SIZE_N; index++) {
			total += inverse.elements[index];
		}
	}

	sizeSink = total;
	return 0;
}
