# Robotics

`Common/Utilities/Math/Robotics`: the kinematics and the path blocks of a robot, each selected by a builder, so a block that is not
configured has no code in the image. Units are metres and seconds; angles and angular speeds are in turns (W4).

| Block | Page | Does |
|---|---|---|
| `Arm` | [Arm](Arm.md) | The forward kinematics, the geometric Jacobian and the damped least squares inverse kinematics of a serial arm from its Denavit-Hartenberg parameters, modified or standard convention, up to six joints; joint limits and a step limit |
| `DifferentialDrive` | [DifferentialDrive](DifferentialDrive.md) | The odometry of a two-wheeled vehicle, midpoint or exact arc integration |
| `Spline::Cubic` | [CubicSpline](CubicSpline.md) | An interpolating cubic through knots, with one of three end conditions; the tridiagonal solve is `Spline/Thomas.h` |
| `Spline::QuinticSegment` | [Splines](Splines.md) | A point-to-point quintic with position, velocity and acceleration at both ends; a plain class |
| `PurePursuit` | [PathFollowing](PathFollowing.md) | Pure pursuit on a polyline: the curvature, or the steering angle with a wheelbase; the lookahead fixed or from the speed |
| `Stanley` | [PathFollowing](PathFollowing.md) | Stanley lateral control of a polyline from the front axle: the steering angle in turns, the gain (softening not in this version) |
| `Impedance` | [Impedance](Impedance.md) | One-axis or Cartesian impedance (force out; Cartesian through an arm's Jacobian to joint torques, with a per-axis force limit; inertia shaping on one axis) and one-axis admittance (position out, the exact sample update) |

The configuration is a captureless lambda that returns a builder. The number type is `float` or `double`.

```cpp
#include <Utilities/Math/Robotics/Mobile/DifferentialDrive.h>


using Odometry = Robotics::DifferentialDrive<+[] {
	return Robotics::DifferentialDriveBuilder<float>()
		.WheelRadius(0.05f)
		.Track(0.30f)
		.ExactArc();
}>;


Odometry drive;
```
