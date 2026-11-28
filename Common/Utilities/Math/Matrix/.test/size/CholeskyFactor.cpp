#include <Utilities/DataTypes.h>
#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Matrix.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <cstddef>

// The Cholesky factor and the inverse of one size, with the status of the factor. SIZE_N and SIZE_SCALAR come from the command line.


using SizeScalar = SIZE_SCALAR;


volatile SizeScalar sizeSink;


uint64 SizeRun(const uint8* data, std::size_t length) {
	Matrix<SIZE_N, SIZE_N, SizeScalar> system;
	for (std::size_t index = 0; index < SIZE_N * SIZE_N; index++) {
		system.elements[index] = static_cast<SizeScalar>(data[index % length]);
	}

	SizeScalar total = SizeScalar{0};
	Result<CholeskyDecomposition<SIZE_N, SizeScalar>, ResultStatus> factored = CholeskyDecomposition<SIZE_N, SizeScalar>::Factor(system);
	if (factored.IsOk()) {
		Matrix<SIZE_N, SIZE_N, SizeScalar> inverse = factored.Value().Inverse();
		for (std::size_t index = 0; index < SIZE_N * SIZE_N; index++) {
			total += inverse.elements[index];
		}
	}

	sizeSink = total;
	return 0;
}
