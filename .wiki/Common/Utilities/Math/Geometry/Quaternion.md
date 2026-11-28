# Quaternion

`Utilities/Math/Geometry/Quaternion.h`: a quaternion `w + x i + y j + z k`, scalar first, and the rotation it represents when it has unit length.

```cpp
#include <Utilities/Math/Geometry/Quaternion.h>
```

## Template parameter

`T` is `float` or `double`. The default value is the identity rotation, (1, 0, 0, 0).

## Members

### w, x, y, z

The four components, public and zero or one by default.

```cpp
Quaternion<float> attitude;
attitude.z = 0.5f;
```

### SlerpLinearDotThreshold

The dot product above which `Slerp` uses the normalized linear interpolation, `0.9995`. It is a `double` constant.

```cpp
double threshold = Quaternion<float>::SlerpLinearDotThreshold;
```

### operator*

The Hamilton product. `a * b` is the rotation of `b` followed by the rotation of `a` when both are unit quaternions.

```cpp
Quaternion<double> current;
Quaternion<double> target;
Quaternion<double> between = current.Conjugate() * target;
```

### Conjugate

The conjugate (w, -x, -y, -z). For a unit quaternion it is the inverse rotation.

```cpp
Quaternion<double> inverse = current.Conjugate();
```

### Dot

The four-component dot product.

```cpp
double cosine = current.Dot(target);
```

### NormSquared

The sum of the squares of the four components.

```cpp
double squared = target.NormSquared();
```

### Norm

The length. It is the square root of `NormSquared` computed from the components divided by the largest magnitude, so a quaternion
with components near the underflow limit keeps its length.

```cpp
double length = target.Norm();
```

### Normalized

The unit quaternion in the same direction. The zero quaternion gives the identity.

```cpp
Quaternion<float> scaled;
scaled.w = 2.0f;
Quaternion<float> unit = scaled.Normalized();
```

### Rotate

The vector rotated by the quaternion. The rotation is `v + 2w (u x v) + 2u x (u x v)` with `u = (x, y, z)`. The quaternion must be a unit quaternion.

```cpp
Quaternion<float> attitude;
ColumnVector<3, float> sensorAxis;
sensorAxis.elements[0] = 1.0f;
ColumnVector<3, float> worldAxis = attitude.Rotate(sensorAxis);
```

With the identity the vector is unchanged.

### FromAxisAngle

The unit quaternion of a rotation by `angle` radians about `axis`. The axis is normalized first, from its components divided by the
largest magnitude, so a tiny axis keeps its direction; a zero axis gives the identity.

```cpp
ColumnVector<3, double> up;
up.elements[2] = 1.0;
Quaternion<double> quarter = Quaternion<double>::FromAxisAngle(up, 3.14159265358979 / 2.0);
```

### ToAxisAngle

The angle and axis of the rotation. The sign is chosen with `w >= 0`, so the angle is in [0, pi] and the short arc is taken. The identity has a zero axis and a zero angle.

```cpp
AxisAngle<double> turn = quarter.ToAxisAngle();
double angle = turn.angle;
double axisZ = turn.axis.elements[2];
```

### Slerp

The interpolation along the short arc from `from` at fraction 0 to `to` at fraction 1 (Shoemake, Animating rotation with quaternion curves, SIGGRAPH 1985). A negative dot product negates the target first, so the short arc is taken. When the dot product is above `SlerpLinearDotThreshold`, the normalized linear interpolation is used.

```cpp
Quaternion<double> identity;
Quaternion<double> middle = Quaternion<double>::Slerp(identity, quarter, 0.5);
```

The midpoint of the identity and the quarter turn is the eighth turn.

## Example: the quarter turn

```cpp
Quaternion<double> turn = Quaternion<double>::FromAxisAngle(up, 3.14159265358979 / 2.0);
ColumnVector<3, double> along;
along.elements[0] = 1.0;
ColumnVector<3, double> turned = turn.Rotate(along);
// turned is (0, 1, 0)
```
