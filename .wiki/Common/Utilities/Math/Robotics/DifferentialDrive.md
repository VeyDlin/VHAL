# DifferentialDrive

`Common/Utilities/Math/Robotics/Mobile/DifferentialDrive.h`: the odometry of a two-wheeled vehicle, from the wheel speeds. The pose is
advanced once per tick by `Update`. Metres and seconds; the heading and the wheel speeds are in turns (a turn is 2 pi radians).

The number type is `float` or `double`. The integration is one of two compile-time choices: `Midpoint` or `ExactArc`. Only the
chosen one is in the image.

## Configuration

Smallest: the midpoint integration.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>()
		.WheelRadius(0.05)
		.Track(0.30)
		.Midpoint();
}>;


Odometry drive;
```

Turns on: the midpoint integration.

Largest: the exact arc integration in place of the midpoint.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


using OdometryArc = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>()
		.WheelRadius(0.05)
		.Track(0.30)
		.ExactArc();
}>;


OdometryArc drive;
```

Turns on: the exact arc integration in place of the midpoint (one of the two is required).

`WheelRadius` and `Track` are required. A radius or a track that is not positive is a compile error, and so is a configuration with
neither or both of `Midpoint` and `ExactArc`.

## Members

### WheelRadius

Sets the wheel radius in metres. Required.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


Robotics::DifferentialDriveBuilder<float> builder = Robotics::DifferentialDriveBuilder<float>().WheelRadius(0.05f);
```

### Track

Sets the distance between the two wheels in metres. Required.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


Robotics::DifferentialDriveBuilder<float> builder = Robotics::DifferentialDriveBuilder<float>().Track(0.30f);
```

### Midpoint

Selects the midpoint integration: the step is taken with the heading at the middle of the step.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


Robotics::DifferentialDriveBuilder<float> builder = Robotics::DifferentialDriveBuilder<float>().Midpoint();
```

### ExactArc

Selects the exact arc integration. The step is the exact arc of a constant speed and a constant turn rate.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


Robotics::DifferentialDriveBuilder<float> builder = Robotics::DifferentialDriveBuilder<float>().ExactArc();
```

### Reset

Sets the pose, in metres and turns. The pose is kept until the next `Reset`.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Track(0.30).ExactArc();
}>;


void StartAt(Odometry& drive) {
	drive.Reset(Robotics::PlanarPose<double>{1.0, 2.0, 0.25});
}
```

### Update

Advances the pose by `dt` seconds at the wheel speeds, in turns per second. A `dt` that is not positive returns `invalidParameter`
and keeps the pose. The result is `ResultStatus::ok` otherwise.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>
#include <Utilities/Result/ResultStatus.h>


using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Track(0.30).Midpoint();
}>;


ResultStatus Step(Odometry& drive) {
	return drive.Update(0.5, 0.6, 0.001);
}
```

### Pose

Returns the pose: `x` and `y` in metres, `theta` in turns. The heading is not wrapped.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<double>().WheelRadius(0.05).Track(0.30).Midpoint();
}>;


Robotics::PlanarPose<double> CurrentPose(const Odometry& drive) {
	return drive.Pose();
}
```

## Equations

The body moves as a unicycle: `x' = v cos(theta)`, `y' = v sin(theta)`, `theta' = omega`. The wheel rim speeds are `r wR` and `r wL`
(`r` the wheel radius, `wR` and `wL` the angular speeds in radians per second), so the body speed and turn rate are

    v = r (wR + wL) / 2,        omega = r (wR - wL) / b,

with `b` the track. The wheel speeds of the API are in turns per second, so each is multiplied by 2 pi first.

Derivation of one step, from the heading `theta0` at the start, with `dt` the step and `phi = omega dt / 2`:

1. The heading is `theta(s) = theta0 + omega s`, and `x` advances by `integral from 0 to dt of v cos(theta0 + omega s) ds`, which is
   `v (sin(theta0 + omega dt) - sin(theta0)) / omega`.
2. Write `A = theta0 + 2 phi` and `B = theta0`. The identity `sin A - sin B = 2 cos((A + B) / 2) sin((A - B) / 2)` gives
   `sin A - sin B = 2 cos(theta0 + phi) sin(phi)`.
3. With `v / omega = v dt / (2 phi)`, the step is `dx = v dt cos(theta0 + phi) S(phi)`, where `S(phi) = sin(phi) / phi`.
4. The same steps for `y`, with `cos A - cos B = -2 sin(theta0 + phi) sin(phi)`, give `dy = v dt sin(theta0 + phi) S(phi)`.
5. The heading advances by `dtheta = omega dt`.

So the exact arc is the step with the factor `S(phi)` at the mid-step heading. `S(0) = 1` is the limit, and the step has no division by
`omega`: the code divides by `phi` only when `phi` is not zero, and `sin(phi) / phi` has no cancellation for a small `phi`.

The midpoint integration replaces `S(phi)` by 1. Its heading and its step are the rectangle rule at the mid-step heading.

## Error of the midpoint

The error vector of one midpoint step is `v dt (1 - S(phi))` times the unit vector of the mid-step heading. For every `phi`,
`sin(phi) <= phi` and `sin(phi) >= phi - phi^3 / 6` for `phi >= 0`, so `0 <= 1 - S(phi) <= phi^2 / 6`. One step's error is therefore at
most `v dt (omega dt)^2 / 24`. The heading of the two integrations is the same, so the error vectors add up: over a time `T`, the
error is at most `v T omega^2 dt^2 / 24`. This is a derived bound. The exact arc has no such error: its only error is the rounding.

## Cost

Each `Update` calls `Sin` and `Cos` of the mid-step heading, and the exact arc also calls `Sin` of `phi`. The float forms are the
polynomials of `Trig.h`, which call no C library function. The double forms call the C library.

Size of one configuration, float, linked with the entry of the size test and minus the entry alone (bytes of flash; the RAM of the
block is zero):

| Configuration | Cortex-M4, hard float | Cortex-M0+, software float |
|---|---|---|
| `Midpoint` | 520 | 3360 |
| `ExactArc` | 576 | 3420 |

Built with `-Os`, GCC 14 or later for the ARM target. The rows are the probes in `.test/size`, and the table is printed by the
size test.

## Tests

`.test/TestDifferentialDrive.cpp`: the straight line (both integrations, exact to rounding); one exact step against the closed form of
the arc; a full circle of 100 steps in double (back to the origin with the heading one turn) and in float; the midpoint against the
exact arc, within the derived bound `v T omega^2 dt^2 / 24`; and a step length that is not positive, refused with `invalidParameter`.
