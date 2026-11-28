# LuDecomposition

`Utilities/Math/Matrix/Lu.h`: the LU decomposition with partial pivoting, PA = LU (Golub and Van Loan, Matrix Computations, 4th ed., section 3.4).

```cpp
#include <Utilities/Math/Matrix/Lu.h>
```

## Template parameters

| Parameter | Meaning |
|---|---|
| `N` | the size of the square matrix, `std::size_t` |
| `T` | `float` or `double` |

## Singularity

`Factor` takes the largest magnitude in each column as the pivot. A pivot whose magnitude is at most the tolerance gives `ResultStatus::singular`. A NaN pivot also gives `singular`.

The tolerance is `toleranceScale * epsilon * N * largest`, where `epsilon` is the machine epsilon of `T`, `N` the size, and `largest` the largest magnitude of any element of the input. A matrix whose scale is small is therefore judged against its own size, not against an absolute value. The default `toleranceScale` is 1. Raise it to call a nearly singular matrix singular; lower it to keep one.

## Members

### Factor

Returns `Result<LuDecomposition<N, T>, ResultStatus>`: the factors, or `singular`.

```cpp
Matrix<3, 3, float> system;
Result<LuDecomposition<3, float>, ResultStatus> factored = LuDecomposition<3, float>::Factor(system);
if (factored.IsErr()) {
    return factored.Error();
}
```

The second argument scales the tolerance.

```cpp
Matrix<2, 2, double> nearly;
nearly(0, 0) = 1.0;
nearly(0, 1) = 1.0;
nearly(1, 0) = 1.0;
nearly(1, 1) = 1.0 + 1e-9;
Result<LuDecomposition<2, double>, ResultStatus> strict = LuDecomposition<2, double>::Factor(nearly, 1e7);
bool refused = strict.IsErr();
```

### Solve

Solves A x = rhs with the factors of A. The factor is computed once; `Solve` runs for each right-hand side.

```cpp
Matrix<3, 3, double> system;
system(0, 0) = 2.0;
system(0, 1) = 1.0;
system(0, 2) = -1.0;
system(1, 0) = -3.0;
system(1, 1) = -1.0;
system(1, 2) = 2.0;
system(2, 0) = -2.0;
system(2, 1) = 1.0;
system(2, 2) = 2.0;
ColumnVector<3, double> rhs;
rhs.elements[0] = 8.0;
rhs.elements[1] = -11.0;
rhs.elements[2] = -3.0;

Result<LuDecomposition<3, double>, ResultStatus> factored = LuDecomposition<3, double>::Factor(system);
ColumnVector<3, double> solution = factored.Value().Solve(rhs);
```

The solution is (2, 3, -1).

### Inverse

The inverse of A, column by column.

```cpp
Matrix<3, 3, double> inverse = factored.Value().Inverse();
```

### Determinant

The determinant: the product of the diagonal of U, with the sign of the row exchanges. The example system has determinant -1.

```cpp
double determinant = factored.Value().Determinant();
```

## Example: a row exchange

The matrix [[0, 1], [1, 0]] has a zero first pivot, so its rows are exchanged. Its determinant is -1, and the solution of 0x + y = 2, x + 0y = 3 is (3, 2).

```cpp
Matrix<2, 2, double> swap;
swap(0, 1) = 1.0;
swap(1, 0) = 1.0;
Result<LuDecomposition<2, double>, ResultStatus> exchanged = LuDecomposition<2, double>::Factor(swap);
double sign = exchanged.Value().Determinant();
ColumnVector<2, double> pair;
pair.elements[0] = 2.0;
pair.elements[1] = 3.0;
ColumnVector<2, double> answer = exchanged.Value().Solve(pair);
```
