# CholeskyDecomposition

`Utilities/Math/Matrix/Cholesky.h`: the Cholesky decomposition A = L L^T of a symmetric positive definite matrix (Golub and Van Loan, Matrix Computations, 4th ed., section 4.2).

```cpp
#include <Utilities/Math/Matrix/Cholesky.h>
```

## Template parameters

| Parameter | Meaning |
|---|---|
| `N` | the size of the square matrix, `std::size_t` |
| `T` | `float` or `double` |

## Input

Only the lower triangle of the input is read: the upper triangle may hold anything. A matrix that is not symmetric gives a result for its lower triangle.

## Square root

Each diagonal value of L is the root of a positive number, taken by `SquareRoot` (`Utilities/Math/SquareRoot.h`), not by `std::sqrt`: the float root is one `vsqrt` on a Cortex-M4 with a single-precision FPU, and the software form is used otherwise. An image that uses the factor links no `errno` and no stdio state for it. The text and RAM of the factor are in the [Matrix README](README.md#cost).

## Positive definiteness

A diagonal value of L that would be zero or negative means the matrix is not positive definite. `Factor` then returns `ResultStatus::singular`. The check also rejects a NaN.

The check has no tolerance, unlike `LuDecomposition`. A singular positive semidefinite matrix can have a diagonal value that rounding leaves positive, and `Factor` then accepts it; `Solve` then divides by a value of rounding size. When the matrix may be singular, check the determinant or the solution.

## Members

### Factor

Returns `Result<CholeskyDecomposition<N, T>, ResultStatus>`.

```cpp
Matrix<2, 2, double> system;
system(0, 0) = 4.0;
system(0, 1) = 99.0;
system(1, 0) = 2.0;
system(1, 1) = 3.0;
Result<CholeskyDecomposition<2, double>, ResultStatus> factored = CholeskyDecomposition<2, double>::Factor(system);
```

The upper element 99 is not read.

### Factor as a constant expression

`Factor(input, decomposition)` returns the status directly, `ok` or `singular`, and fills the decomposition given. This form is a constant
expression, so a builder that inverts a matrix at compile time uses it: the Kalman builder's steady gain is one. `Factor(input)` wraps it
in a `Result`.

```cpp
#include <Utilities/Math/Matrix/Cholesky.h>
#include <Utilities/Math/Matrix/Matrix.h>

constexpr CholeskyDecomposition<2, double> ConstantFactor() {
	Matrix<2, 2, double> system;
	system(0, 0) = 4.0;
	system(1, 0) = 2.0;
	system(1, 1) = 3.0;
	CholeskyDecomposition<2, double> decomposition;
	CholeskyDecomposition<2, double>::Factor(system, decomposition);
	return decomposition;
}
```

A constant evaluation takes the software square root of `SquareRoot.h`, which is within one ulp of the correctly rounded root.

### Solve

Solves A x = rhs: forward substitution with L, then backward with L^T.

```cpp
ColumnVector<2, double> rhs;
rhs.elements[0] = 6.0;
rhs.elements[1] = 5.0;
ColumnVector<2, double> solution = factored.Value().Solve(rhs);
```

The solution is (1, 1).

### Inverse

The inverse of A, column by column. It is a constant expression, as is `Solve`.

```cpp
Matrix<2, 2, double> inverse = factored.Value().Inverse();
```

For this matrix the inverse is [[0.375, -0.25], [-0.25, 0.5]].

### Determinant

The square of the product of the diagonal of L, which is the determinant of A. For the matrix above it is 8.

```cpp
double determinant = factored.Value().Determinant();
```

## Example: a rejected matrix

[[1, 2], [2, 1]] is indefinite: the second diagonal value of L would be 1 - 4 = -3.

```cpp
Matrix<2, 2, double> indefinite;
indefinite(0, 0) = 1.0;
indefinite(0, 1) = 2.0;
indefinite(1, 0) = 2.0;
indefinite(1, 1) = 1.0;
Result<CholeskyDecomposition<2, double>, ResultStatus> refused = CholeskyDecomposition<2, double>::Factor(indefinite);
bool isSingular = refused.IsErr() && refused.Error() == ResultStatus::singular;
```
