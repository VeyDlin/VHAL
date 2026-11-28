#include <Utilities/Math/Matrix/Matrix.h>
#include <VhalCheck.h>


// Host tests of Matrix: the identities of the zero and identity matrices, the transpose, the sum, the difference, the scalar product,
// and the product of a 2x3 by a 3x2 matrix against its hand-computed value.


namespace {


// The 2x3 matrix [[1, 2, 3], [4, 5, 6]] and the 3x2 matrix [[7, 8], [9, 10], [11, 12]] have the product [[58, 64], [139, 154]].
void CheckProductHandComputed() {
	Matrix<2, 3, float> left;
	left(0, 0) = 1.0f;
	left(0, 1) = 2.0f;
	left(0, 2) = 3.0f;
	left(1, 0) = 4.0f;
	left(1, 1) = 5.0f;
	left(1, 2) = 6.0f;

	Matrix<3, 2, float> right;
	right(0, 0) = 7.0f;
	right(0, 1) = 8.0f;
	right(1, 0) = 9.0f;
	right(1, 1) = 10.0f;
	right(2, 0) = 11.0f;
	right(2, 1) = 12.0f;

	Matrix<2, 2, float> product = left * right;
	VHAL_CHECK_NEAR(product(0, 0), 58.0, 1e-6);
	VHAL_CHECK_NEAR(product(0, 1), 64.0, 1e-6);
	VHAL_CHECK_NEAR(product(1, 0), 139.0, 1e-6);
	VHAL_CHECK_NEAR(product(1, 1), 154.0, 1e-6);
}


// The identity is neutral for the product on both sides; the zero matrix is neutral for the sum.
void CheckIdentityAndZero() {
	Matrix<3, 3, double> sample;
	for (std::size_t index = 0; index < 9; index++) {
		sample.elements[index] = static_cast<double>(index) - 3.5;
	}

	Matrix<3, 3, double> identity = Matrix<3, 3, double>::Identity();
	Matrix<3, 3, double> leftProduct = identity * sample;
	Matrix<3, 3, double> rightProduct = sample * identity;
	Matrix<3, 3, double> sum = sample + Matrix<3, 3, double>::Zero();
	for (std::size_t index = 0; index < 9; index++) {
		VHAL_CHECK_NEAR(leftProduct.elements[index], sample.elements[index], 1e-12);
		VHAL_CHECK_NEAR(rightProduct.elements[index], sample.elements[index], 1e-12);
		VHAL_CHECK_NEAR(sum.elements[index], sample.elements[index], 1e-12);
	}
}


// The transpose swaps the indices; the transpose of the transpose is the matrix.
void CheckTranspose() {
	Matrix<2, 3, float> sample;
	for (std::size_t index = 0; index < 6; index++) {
		sample.elements[index] = static_cast<float>(index + 1);
	}

	Matrix<3, 2, float> transposed = sample.Transposed();
	VHAL_CHECK_NEAR(transposed(0, 0), 1.0, 1e-6);
	VHAL_CHECK_NEAR(transposed(0, 1), 4.0, 1e-6);
	VHAL_CHECK_NEAR(transposed(2, 1), 6.0, 1e-6);

	Matrix<2, 3, float> back = transposed.Transposed();
	for (std::size_t index = 0; index < 6; index++) {
		VHAL_CHECK_NEAR(back.elements[index], sample.elements[index], 1e-6);
	}
}


// Sum, difference and the scalar product act on each element.
void CheckElementwise() {
	Matrix<1, 3, double> first;
	Matrix<1, 3, double> second;
	for (std::size_t index = 0; index < 3; index++) {
		first.elements[index] = static_cast<double>(index + 1);
		second.elements[index] = 10.0;
	}

	Matrix<1, 3, double> sum = first + second;
	Matrix<1, 3, double> difference = second - first;
	Matrix<1, 3, double> scaled = first * 0.5;
	VHAL_CHECK_NEAR(sum(0, 0), 11.0, 1e-12);
	VHAL_CHECK_NEAR(sum(0, 2), 13.0, 1e-12);
	VHAL_CHECK_NEAR(difference(0, 1), 8.0, 1e-12);
	VHAL_CHECK_NEAR(scaled(0, 2), 1.5, 1e-12);
}


// A 1x1 gain and a 1x3 row times a 3x1 column: the sizes of a product set the size of the result.
void CheckSizesOfProduct() {
	Matrix<1, 1, float> gain = Matrix<1, 1, float>::Identity();
	VHAL_CHECK_NEAR(gain(0, 0), 1.0, 1e-6);

	Matrix<1, 3, float> row;
	row(0, 0) = 1.0f;
	row(0, 1) = 2.0f;
	row(0, 2) = 3.0f;

	Matrix<3, 1, float> column;
	column(0, 0) = 4.0f;
	column(1, 0) = 5.0f;
	column(2, 0) = 6.0f;

	Matrix<1, 1, float> dot = row * column;
	VHAL_CHECK_NEAR(dot(0, 0), 32.0, 1e-6);

	Matrix<3, 3, float> outer = column * row;
	VHAL_CHECK_NEAR(outer(2, 1), 12.0, 1e-6);
}


}


int main() {
	CheckProductHandComputed();
	CheckIdentityAndZero();
	CheckTranspose();
	CheckElementwise();
	CheckSizesOfProduct();
	return VhalCheck::Finish("Matrix");
}
