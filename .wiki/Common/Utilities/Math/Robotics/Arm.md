# Arm

`Common/Utilities/Math/Robotics/Arm/Arm.h`: the forward kinematics and the geometric Jacobian of a serial arm from its Denavit-Hartenberg
parameters, in the modified (Craig) convention. Units: metres, and angles and revolute variables in turns (one turn is 2 pi radians).
The number type is `float` or `double`. Up to six joints, revolute or prismatic.

The inverse kinematics and the standard convention are not in this version (see the notes at the end).

## Sources

- The modified convention: the parameters are assigned as in Armstrong, Khatib and Burdick (1986), section 6 and Table A1 of the
  paper (the convention, `alpha_{i-1}` and `a_{i-1}` in row `i`). The geometric definition of the modified parameters (the transverse
  vector normal to one of the two joint axes, the joint axis `z_i` of frame `i`) is in NASA Technical Paper 2585 (1986), section
  "Modified Denavit-Hartenberg Parameters". The product of the four elementary transforms follows from that definition: rotate about
  `x_{i-1}` by `alpha_{i-1}`, translate along `x_{i-1}` by `a_{i-1}`, rotate about `z_i` by `theta_i`, translate along `z_i` by `d_i`.
  The product is derived in this track from those definitions; the book's equation for it (Craig 2005, ch. 3) is not read.
- The forward kinematics as the product of the joint transforms, `T_0n = T_01 ... T_n-1,n` (eq. C.1): Lynch and Park (2017),
  *Modern Robotics*, preprint of May 2017, Appendix C, p. 585. The book states it for the standard convention; the modified
  transforms enter the same product.
- The Jacobian: Lynch and Park (2017), section 5.1.1, eqs. (5.6) to (5.8) and Definition 5.1 (p. 180): the space Jacobian's columns are
  the joint screws carried to the tip. A revolute column is the axis `z_i` with the tip's lever arm `p_e - p_i`; a prismatic column is
  the axis alone. The linear velocity of a turn is `2 pi` times the lever arm cross the axis, because a turn is `2 pi` radians.

## The convention

Row `i` of the table holds `a_{i-1}`, `alpha_{i-1}` (the link before the joint), `d_i` and the offset of `theta_i`. The transform of the
joint is

    T_i = Rx(alpha) Tx(a) Rz(theta + q) Tz(d)        revolute, q in turns
    T_i = Rx(alpha) Tx(a) Rz(theta) Tz(d + q)        prismatic, q in metres

The pose is `T_1 T_2 ... T_N`. The last frame's origin lies on the last joint's axis, so a tip that is offset from that axis needs a
row of its own. The planar arm of the example below has its tip on the third frame.

## Builder

`Robotics::ArmBuilder<T>` (`T` is `float` or `double`):

- `Modified()` is required. A configuration without it is refused: `Arm: Convention is required`.
- `Revolute(a, alpha, d, theta)` and `Prismatic(a, alpha, d, theta)` add one joint row, in order from the base. `a` and `d` are
  metres, `alpha` and `theta` are turns.
- One to six joints. Seven or more: `Arm: at most six joints`.

The builder's queries (`HasConvention`, `ConventionValue`, `JointCount`, `Joint`) are used by the class; a program does not need them.

## Public members

`Robotics::Arm<Make>`, where `Make` is a captureless lambda returning the builder:

- `jointCount`: the number of joints, a constant expression. The joint variables and the Jacobian are sized from it.
- `Forward(q)`: the pose of the last frame in the base frame, a `Matrix<4, 4, T>`. `q` is a `ColumnVector<jointCount, T>`.
- `Jacobian(q)`: the geometric Jacobian at `q`, a `Matrix<6, jointCount, T>`. Rows 0 to 2 are the linear velocity of the tip in metres
  per turn (or per metre); rows 3 to 5 the angular velocity in turns per turn (or per metre).

Smallest: two revolute joints, forward kinematics and Jacobian at one configuration.

```cpp
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f);
}>;


static_assert(Planar::jointCount == 2);


void Use() {
	Planar arm;
	ColumnVector<2, float> q{};
	q.elements[0] = 0.1f;
	q.elements[1] = 0.2f;
	Matrix<4, 4, float> pose = arm.Forward(q);
	Matrix<6, 2, float> jacobian = arm.Jacobian(q);
	(void)pose;
	(void)jacobian;
}
```

Turns on: two revolute joints, the Jacobian of the tip; the second joint is one metre from the first.

Largest of this version: six joints, one prismatic, in double precision.

```cpp
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Wrist = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.25, 0.1, 0.0)
		.Revolute(0.3, 0.0, 0.0, 0.0)
		.Prismatic(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.25, 0.0, 0.0)
		.Revolute(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.0, 0.1, 0.0);
}>;


static_assert(Wrist::jointCount == 6);


void Use() {
	Wrist arm;
	ColumnVector<6, double> q{};
	q.elements[2] = 0.05;
	Matrix<4, 4, double> pose = arm.Forward(q);
	Matrix<6, 6, double> jacobian = arm.Jacobian(q);
	(void)pose;
	(void)jacobian;
}
```

Turns on: six joints, one prismatic (the third joint, in metres), the modified rows of a six-axis wrist.

Use, once per tick:

```cpp
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f);
}>;


void Tick(Planar& planar, float jointOne, float jointTwo) {
	ColumnVector<2, float> q{};                  // joint variables in turns
	q.elements[0] = jointOne;
	q.elements[1] = jointTwo;
	Matrix<4, 4, float> pose = planar.Forward(q);
	(void)pose;
}
```

## Tests

`Robotics/.test/TestArm.cpp`: the planar arm at q = 0 (the pose derived by hand: tip at (1.5, 0, 0), identity rotation), at the closed
form for a generic configuration in double and float, at a base rotation of a quarter turn, and the Jacobian against the closed form and
against central differences (bound 1e-8, derived in the test comment).

`Robotics/.test/TestArmTable.cpp`: the six-joint arm of Armstrong, Khatib and Burdick (1986), Table A1, with the rows of the table in turns.
The pose at q = 0 (tip at (0.4115, 0.1501, 0.4331) m, identity rotation) and at a quarter turn of the base are derived by hand from the
table in the test comment. The paper gives no pose, so these values are derived in this track and are not read from the source. A
geometric check needs no pose: the wrist centre is at the same distance from the axis of joint 2 at two base angles. The Jacobian is
checked against central differences (bound 1e-8, derived in the test comment).

Teeth: the revolute linear column without its `2 pi` factor fails five checks of `TestArm`; the sign of the twist in the transform fails
eight checks of `TestArmTable`.

Compile-fail snippets (`.test/BuilderErrors`): no convention; seven joints.

## Notes

- The standard convention is deferred: its source is not read. A `Standard()` call is refused at compile time until it is.
- The inverse kinematics, the joint limits and the step limit are the next part of this block.
- The Jacobian's angular rows are in turns per turn; a program that needs radians multiplies them by `2 pi`.
