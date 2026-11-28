# Rotation

`Utilities/Math/Geometry/Rotation.h`: the rotation matrix of a unit quaternion, the quaternion of a rotation matrix, and the SO(3) exponential and logarithm.

```cpp
#include <Utilities/Math/Geometry/Rotation.h>
```

The functions are templates on `T` (`float` or `double`).

## ToRotationMatrix

The 3 by 3 rotation matrix of a unit quaternion (Kuipers, Quaternions and Rotation Sequences, 1999, section 5.4). Constexpr.

```cpp
Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(up, 3.14159265358979 / 2.0);
Matrix<3, 3, double> rotation = ToRotationMatrix(quarter);
// rotation(0, 1) is -1, rotation(1, 0) is 1
```

## FromRotationMatrix

The unit quaternion of a rotation matrix, by Shepperd's method (Shepperd, J. Guidance and Control, 1978). The largest of the trace and the three diagonal terms chooses the component computed directly. The result is q or -q.

```cpp
Quaternion<double> recovered = FromRotationMatrix(rotation);
```

The matrix must be a rotation matrix. A matrix that is not one gives no meaningful quaternion.

## SO3Exp

The unit quaternion of a rotation vector `omega`: the angle is the length of `omega`, the axis is `omega` divided by that length (Murray, Li and Sastry, A Mathematical Introduction to Robotic Manipulation, 1994, chapter 2). Below an angle of the square root of the machine epsilon of `T` (about 1.5e-8 for double and 3.4e-4 for float) the series (1, omega / 2) is returned.

```cpp
ColumnVector<3, double> omega;
omega.elements[2] = 3.14159265358979 / 2.0;
Quaternion<double> fromVector = SO3Exp(omega);
// fromVector is (cos 45, 0, 0, sin 45)
```

## SO3Log

The rotation vector of a unit quaternion, the inverse of `SO3Exp`. The result is the angle times the axis of the short arc, so its length is in [0, pi].

```cpp
ColumnVector<3, double> back = SO3Log(fromVector);
// back is omega, for lengths below pi
```

The logarithm is computed from the quaternion, not from the trace of the matrix, which loses accuracy near zero and near pi.

## Example: a round trip

```cpp
ColumnVector<3, double> vector;
vector.elements[0] = 0.3;
vector.elements[1] = -0.5;
vector.elements[2] = 0.2;
ColumnVector<3, double> same = SO3Log(SO3Exp(vector));
```
