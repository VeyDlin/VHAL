# Matrix

`Common/Utilities/Math/Matrix/`: a fixed-size matrix, a column vector, and two solvers, LU with partial pivoting and Cholesky.

| Header | Provides |
|---|---|
| `Matrix.h` | `MatrixScalar`, `Matrix<Rows, Cols, T>`, `ColumnVector<N, T>` |
| `Lu.h` | `LuDecomposition<N, T>` |
| `Cholesky.h` | `CholeskyDecomposition<N, T>` |

The types are float and double only. A `Matrix` of any other element type is a compile error. The sizes are template arguments, so a product whose inner sizes differ is a compile error, and a non-square matrix given to a solver is a compile error.

Nothing is configured at run time. A header that is not included adds no code, and each template is instantiated only for the sizes and types it is used with.

## Pages

- [Matrix](Matrix.md): the type, its operations and the column vector
- [Lu](Lu.md): the LU factor, its solve, inverse and determinant, and the singularity tolerance
- [Cholesky](Cholesky.md): the Cholesky factor for symmetric positive definite matrices

## Errors

The factor functions return `Result<Decomposition, ResultStatus>`. A singular matrix, or a matrix that is not positive definite where that is required, gives `ResultStatus::singular`. No exception is thrown.

## Cost

Measured on a Cortex-M4 with `-Os` (`Matrix/.test/size/Size.cmake`, the text of each operation minus a baseline with the same input and output):

| Operation | Size | Scalar | Text (bytes) | RAM (bytes) |
|---|---:|---|---:|---:|
| `MatrixCore` | 3 | float | 440 | 0 |
| `MatrixCore` | 3 | double | 1148 | 0 |
| `MatrixCore` | 6 | float | 448 | 0 |
| `MatrixCore` | 6 | double | 1168 | 0 |
| `LuFactor` | 3 | float | 680 | 0 |
| `LuFactor` | 3 | double | 2188 | 0 |
| `LuFactor` | 6 | float | 692 | 0 |
| `LuFactor` | 6 | double | 2168 | 0 |
| `CholeskyFactor` | 6 | float | 620 | 392 |
| `CholeskyFactor` | 6 | double | 2680 | 392 |

`MatrixCore` is the sum, difference, scalar product, product and transpose of two square matrices. `LuFactor` and `CholeskyFactor` are the factor and the inverse of one matrix. The 392 bytes of RAM in the Cholesky rows are the C library's impure data and stdio streams (`_impure_data`), which the square root reaches through `errno` on its error path. Any image that calls `sqrt` pays them once, whichever function calls it first.

Double costs more than float on a single-precision FPU, which has no double unit: the arithmetic is in the C library, and the calls move each operand between the register files.
