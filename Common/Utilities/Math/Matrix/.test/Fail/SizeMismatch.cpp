// expect: no match for
// one error
#include <Utilities/Math/Matrix/Matrix.h>


void Multiply() {
	Matrix<2, 3, float> left;
	Matrix<2, 3, float> right;
	Matrix<2, 3, float> product = left * right;
}
