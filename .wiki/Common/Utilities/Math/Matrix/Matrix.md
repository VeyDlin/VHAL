# Matrix

`Utilities/Math/Matrix/Matrix.h`: a matrix of `Rows` by `Cols` elements, stored row by row, and the column vector `ColumnVector<N, T>`.

```cpp
#include <Utilities/Math/Matrix/Matrix.h>
```

## Template parameters

| Parameter | Meaning |
|---|---|
| `Rows` | number of rows, `std::size_t` |
| `Cols` | number of columns, `std::size_t` |
| `T` | element type, `float` or `double` (the `MatrixScalar` concept) |

## Members

### elements

The storage: `Rows * Cols` elements, row by row. Element (row, column) is at `row * Cols + column`. Zero-initialised.

```cpp
Matrix<2, 2, float> gain;
gain.elements[0] = 1.0f;
```

### Zero

The matrix of zeros.

```cpp
Matrix<3, 3, float> none = Matrix<3, 3, float>::Zero();
```

### Identity

The identity. It exists only for a square matrix (`requires (Rows == Cols)`).

```cpp
Matrix<3, 3, double> identity = Matrix<3, 3, double>::Identity();
```

### operator()

Element access by row and column, read and write. No bounds check is made: an index outside the matrix is undefined behaviour.

```cpp
Matrix<2, 3, float> sample;
sample(1, 2) = 6.0f;
float corner = sample(1, 2);
```

### Transposed

The transpose, which has the sizes swapped.

```cpp
Matrix<2, 3, float> sample;
Matrix<3, 2, float> flipped = sample.Transposed();
```

### operator+ and operator-

Element-wise sum and difference of two matrices of the same size.

```cpp
Matrix<3, 3, double> sum = Matrix<3, 3, double>::Identity() + Matrix<3, 3, double>::Identity();
Matrix<3, 3, double> difference = sum - Matrix<3, 3, double>::Identity();
```

### operator* with a scalar

Every element multiplied by the scalar. The scalar has the matrix's element type.

```cpp
Matrix<3, 3, float> half = Matrix<3, 3, float>::Identity() * 0.5f;
```

### operator* with a matrix

The matrix product. The left operand's `Cols` must equal the right operand's `Rows`; otherwise no overload matches and the program does not compile. The result has the left operand's `Rows` and the right operand's `Cols`.

```cpp
Matrix<3, 2, float> a;
Matrix<2, 4, float> b;
Matrix<3, 4, float> c = a * b;
Matrix<2, 3, float> t = a.Transposed();
Matrix<3, 3, float> s = a * t + Matrix<3, 3, float>::Identity() * 0.5f;
float value = s(1, 2);
```

## ColumnVector

`ColumnVector<N, T>` is `Matrix<N, 1, T>`. Its elements are `elements[0]` to `elements[N - 1]`.

```cpp
ColumnVector<3, double> force;
force.elements[0] = 1.0;
force.elements[2] = -0.5;
ColumnVector<3, double> zero = ColumnVector<3, double>::Zero();
Matrix<3, 3, double> outer = force * force.Transposed();
```

The name `Vector` is not used, because `Memory::Vector` is already a type in the tree.

## Concept

`MatrixScalar<T>` is satisfied by `float` and `double` only.

```cpp
template<MatrixScalar T>
T Twice(T value) {
    return value + value;
}
```
