// expect: cannot convert
// one error
#include <Utilities/Math/Matrix/Lu.h>


void Factor() {
	Matrix<2, 3, float> rectangular;
	LuDecomposition<3, float>::Factor(rectangular);
}
