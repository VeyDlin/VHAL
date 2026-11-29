# Geometry

`Common/Utilities/Math/Geometry/`: rotations in three representations: the unit quaternion, the rotation matrix, and the ZYX Euler angles, with the SO(3) exponential and logarithm.

| Header | Provides |
|---|---|
| `Quaternion.h` | `AxisAngle<T>`, `Quaternion<T>`: product, conjugate, norm, rotation of a vector, axis and angle, slerp |
| `Rotation.h` | `ToRotationMatrix`, `FromRotationMatrix`, `SO3Exp`, `SO3Log` |
| `Euler.h` | `EulerZyx<T>`, `ToEulerZyx`, `FromEulerZyx` |

The types are float and double only. The rotation matrix is `Matrix<3, 3, T>` and the vector is `ColumnVector<3, T>` from `Utilities/Math/Matrix/Matrix.h`.

Nothing is configured at run time. Each function is a template and is instantiated only for the types it is used with. The trigonometric functions are used only by the functions that call them: a program that only multiplies quaternions and rotates vectors does not use `sin` or `cos`.

## Conventions

- A quaternion is `w + x i + y j + z k`, scalar first, with the Hamilton product (Kuipers, Quaternions and Rotation Sequences, 1999).
- A rotation quaternion has unit length. `Rotate`, `ToRotationMatrix` and `ToEulerZyx` assume it. `Normalized` makes it unit length.
- Angles are in radians.
- The Euler convention is ZYX, intrinsic: the rotation is `Rz(yaw) Ry(pitch) Rx(roll)`. No other sequence is provided.

## Pages

- [Quaternion](Quaternion.md): the type, its operations, the axis and angle, and slerp
- [Rotation](Rotation.md): the rotation matrix, its inverse, and the SO(3) exponential and logarithm
- [Euler](Euler.md): the ZYX angles and the gimbal lock

## Cost

Measured on a Cortex-M4 with `-Os` (`Geometry/.test/size/Size.cmake`, the text of each operation minus a baseline with the same input and output):

| Operation | Scalar | Text (bytes) | RAM (bytes) |
|---|---|---:|---:|
| `QuaternionProduct` | float | 188 | 0 |
| `QuaternionProduct` | double | 1136 | 0 |
| `QuaternionRotate` | float | 180 | 0 |
| `QuaternionRotate` | double | 1104 | 0 |

The rotation, the axis and angle, slerp and the Euler conversions are not in this table: they use `Sin`, `Cos`, `Atan2`, `Asin` and `Acos` of [Trig.h](../Trig.md) for `float`, and the C library for `double`. On a Cortex-M4 with the hard FPU, `-Os`, a `float` round trip through `FromEulerZyx` and `ToEulerZyx` costs 1424 bytes of text and no RAM; with the library's sine, cosine, atan2 and asin it costs 6256 bytes of text and 392 bytes of RAM. On a Cortex-M0+ the two are 6424 and 11788 bytes of text. The float results of the Euler conversions and of `Slerp` carry the error of the `Asin`, `Acos` and `Atan2` of [Trig.h](../Trig.md) on their angles: at most 6e-7 rad for `Asin` and `Acos`, and 5e-7 rad for `Atan2`.
