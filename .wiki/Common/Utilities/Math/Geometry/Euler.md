# EulerZyx

`Utilities/Math/Geometry/Euler.h`: Tait-Bryan angles in the ZYX order, intrinsic: the rotation is `Rz(yaw) Ry(pitch) Rx(roll)` (Diebel, Representing Attitude: Euler Angles, Unit Quaternions, and Rotation Vectors, 2006).

```cpp
#include <Utilities/Math/Geometry/Euler.h>
```

## Template parameter

`T` is `float` or `double`. The angles are in radians.

## Members

### EulerZyx

A struct of three values, zero by default.

```cpp
EulerZyx<double> angles;
angles.yaw = 0.5236;
angles.pitch = -0.3491;
angles.roll = 0.1745;
```

### yaw, pitch, roll

The rotation about z, then y, then x, as the fields `yaw`, `pitch` and `roll`.

### ToEulerZyx

The angles of a unit quaternion. The ranges are yaw and roll in (-pi, pi] and pitch in [-pi / 2, pi / 2].

```cpp
Quaternion<double> attitude = FromEulerZyx(angles);
EulerZyx<double> back = ToEulerZyx(attitude);
```

### FromEulerZyx

The unit quaternion of the angles.

```cpp
Quaternion<double> fromAngles = FromEulerZyx(angles);
```

## Gimbal lock

At a pitch of plus or minus pi / 2 the roll and the yaw turn about the same axis, so only their combination is defined. When `|sin(pitch)| >= 1 - 2 eps`, where `eps` is the machine epsilon of `T`, the pitch is within about `2 sqrt(eps)` of pi / 2 (about 3e-8 for double and 7e-4 for float). `ToEulerZyx` then sets `roll` to zero and gives the whole rotation to `yaw`. The test is made on the sine computed from the quaternion, so rounding moves this edge by a few epsilons. Either way the rotation is kept to within the distance of `pitch` from pi / 2, plus a few machine epsilons; the caller can compare `pitch` with pi / 2 to see that the lock occurred.

```cpp
EulerZyx<double> lockAngles;
lockAngles.yaw = 0.3;
lockAngles.pitch = 1.5707963267948966;
lockAngles.roll = 0.7;
EulerZyx<double> locked = ToEulerZyx(FromEulerZyx(lockAngles));
// locked.roll is 0; locked.pitch is pi / 2; the rotation equals that of lockAngles
```

## Example: a round trip

```cpp
EulerZyx<float> start;
start.yaw = 0.5f;
start.pitch = -0.3f;
start.roll = 0.2f;
EulerZyx<float> round = ToEulerZyx(FromEulerZyx(start));
```
