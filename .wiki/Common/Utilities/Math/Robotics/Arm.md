# Arm

`Common/Utilities/Math/Robotics/Arm/Arm.h`: the forward kinematics, the geometric Jacobian and the damped least squares inverse
kinematics of a serial arm from its Denavit-Hartenberg parameters, in the modified (Craig) or the standard (distal) convention, chosen by
the builder. Units: metres, and angles and revolute variables in turns (one turn is 2 pi radians). The number type is `float` or
`double`. Up to six joints, revolute or prismatic.

## Sources

- The standard convention: Kuchenbecker, K. J., "MEAM 520: Denavit-Hartenberg (DH)", Lecture 5, University of Pennsylvania, MEAM
  Department, 2012, p. 15, the transform `A_i = Rot_z(theta_i) Trans_z(d_i) Trans_x(a_i) Rot_x(alpha_i)` and its matrix, and p. 14, the
  four parameters (as restated there, citing Denavit and Hartenberg 1955, "A kinematic notation for lower-pair mechanisms based on
  matrices"). The source's indices are used: `d_i` and `theta_i` are on `z_{i-1}`. Read as the source file of this track, not from the
  original paper.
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
- The inverse kinematics: Lynch and Park (2017), section 6.2.2, the Newton-Raphson step with the pseudoinverse, eq. (6.6), read as
  extracted text. The damping is not in that section: `dq = J^T (J J^T + lambda^2 I)^-1 e` is the damped least squares of Wampler
  (1986) and Buss (2004), a labelled addition for the singular configurations. Its bound `|dq| <= |e| / (2 lambda)` is derived in this
  track from the singular values of the operator (section "Inverse kinematics" below).

## The convention

Row `i` of the table holds `a_{i-1}`, `alpha_{i-1}` (the link before the joint), `d_i` and the offset of `theta_i`. The transform of the
joint is

    T_i = Rx(alpha) Tx(a) Rz(theta + q) Tz(d)        revolute, q in turns
    T_i = Rx(alpha) Tx(a) Rz(theta) Tz(d + q)        prismatic, q in metres

The pose is `T_1 T_2 ... T_N`. The last frame's origin lies on the last joint's axis, so a tip that is offset from that axis needs a
row of its own. The planar arm of the examples below has its tip on the third frame.

The standard convention (`Standard()`) is the other choice of the table. Its transform of joint `i` is

    T_i = Rz(theta + q) Tz(d) Tx(a) Rx(alpha)        revolute, q in turns
    T_i = Rz(theta) Tz(d + q) Tx(a) Rx(alpha)        prismatic, q in metres

with the joint's axis the `z` axis of the frame before the joint, so a planar two-link arm needs two rows (its tip is the origin of the
second frame). The two conventions describe the same chains: the regrouping of the standard product into the modified rows is in the
section "Standard and modified" below.

## Builder

`Robotics::ArmBuilder<T>` (`T` is `float` or `double`):

- One of `Modified()` or `Standard()` is required. A configuration without either is refused: `Arm: Convention is required`. Both is
  refused: `Arm: Modified and Standard are exclusive`.
- `Revolute(a, alpha, d, theta)` and `Prismatic(a, alpha, d, theta)` add one joint row, in order from the base. `a` and `d` are
  metres, `alpha` and `theta` are turns.
- One to six joints. Seven or more: `Arm: at most six joints`.
- `InverseKinematics(task, maximumIterations, damping)`: `task` is `Robotics::Task::position` (three rows) or `Robotics::Task::pose`
  (six rows). `maximumIterations` is the most steps one `Solve` call takes. `damping` is the initial `lambda`, which
  `SetDamping` changes. A zero maximum is refused: `Arm: InverseKinematics needs at least one iteration`.
- `StepLimit(turns)`: the largest change of any joint in one step (metres for a prismatic joint). It needs `InverseKinematics`:
  `Arm: StepLimit needs InverseKinematics`. A value that is not positive is refused: `Arm: StepLimit is not positive`.
- `JointLimits()`: declares `SetJointLimits`. Without it, the solver clamps nothing and no bound is built.

The builder's queries (`HasConvention`, `ConventionValue`, `JointCount`, `Joint`, and the module queries) are used by the class; a
program does not need them.

## Public members

`Robotics::Arm<Make>`, where `Make` is a captureless lambda returning the builder:

- `jointCount`: the number of joints, a constant expression. The joint variables and the Jacobian are sized from it.
- `Forward(q)`: the pose of the last frame in the base frame, a `Matrix<4, 4, T>`. `q` is a `ColumnVector<jointCount, T>`.
- `Jacobian(q)`: the geometric Jacobian at `q`, a `Matrix<6, jointCount, T>`. Rows 0 to 2 are the linear velocity of the tip in metres
  per turn (or per metre); rows 3 to 5 the angular velocity in turns per turn (or per metre).
- `Solve(target, q, steps)` (declared with `InverseKinematics`): `target` is the goal pose, a `Matrix<4, 4, T>`. It takes at most
  `steps` steps; a count above the builder's maximum is `outOfRange`, and `q` is then unchanged. The status is `ok` when the error
  at `q` is within the tolerance (`q` is then the answer), `inProgress` when the steps are used up (`q` holds the last step), and
  `singular` when a step cannot be taken (`q` is unchanged).
- `SetDamping(lambda)` (declared with `InverseKinematics`): a negative value is `invalidParameter` and the old one is kept.
- `SetStepLimit(turns)` (declared with `StepLimit`): a value that is not positive is `invalidParameter`.
- `SetJointLimits(index, lower, upper)` (declared with `JointLimits`): an index out of range is `outOfRange`; a lower limit above the
  upper one is `invalidParameter`. The limits are in the units of the joint variable (turns, or metres for a prismatic joint).
- `positionTolerance` and `orientationTolerance`: the tolerances of `Solve`, `1e-5` (the norm of the position error in metres, and the
  norm of the orientation error in turns).

The methods `SetDamping`, `SetStepLimit`, `SetJointLimits` and `Solve` are declared only when their module is in the configuration. A
call without the module is a compile error (`SetDamping` in `.test/BuilderErrors/arm_damping_without_ik.cpp`).

## Inverse kinematics

Each step is the damped least squares step on the task rows of the Jacobian, with `e` the task error and `lambda` the damping:

    dq = J^T (J J^T + lambda^2 I)^-1 e

- The task error is the position error `target - reached` in metres (rows 0 to 2) and, for the pose, the rotation vector of
  `R_target R_current^T` in turns (rows 3 to 5, the base frame, the Jacobian's angular convention).
- The step is scaled, not clipped, so that the largest `|dq_i|` is the step limit when it is above it. Then the joints are clamped to
  their limits.
- The matrix `J J^T + lambda^2 I` is factored by Cholesky. A factorisation that fails (for example `lambda = 0` at a singular
  configuration) returns `singular` and leaves `q` unchanged.
- Bound (derived). The operator `J^T (J J^T + lambda^2 I)^-1` has singular values `s / (s^2 + lambda^2)` for the singular values `s`
  of `J`. Their maximum over `s` is `1 / (2 lambda)` (at `s = lambda`), so `|dq| <= |e| / (2 lambda)` for every configuration, and
  near a singular configuration the step stays that bounded.
- The linearised error after one step is `lambda^2 (J J^T + lambda^2 I)^-1 e`, so each singular value of `J` contracts the error by
  `lambda^2 / (s^2 + lambda^2)`. Away from a singularity the contraction is small, and the start is a few steps from the answer.

The owner's largest configuration on the pose (the one with every module):

```cpp
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Task = Robotics::Task;


using Wrist = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<double>()
		.Modified()
		.Revolute(0.0, 0.25, 0.1, 0.0)
		.Revolute(0.3, 0.0, 0.0, 0.0)
		.Prismatic(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.25, 0.0, 0.0)
		.Revolute(0.0, -0.25, 0.0, 0.0)
		.Revolute(0.0, 0.0, 0.1, 0.0)
		.JointLimits()
		.InverseKinematics(Task::pose, 20, 0.05)
		.StepLimit(0.0318);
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

Turns on: six joints, one prismatic (the third joint, in metres), joint limits, inverse kinematics on the pose (20 steps, damping 0.05), and
a step limit of 0.0318 turns (0.2 rad).

The smallest configuration with inverse kinematics, once per control tick (one bounded call):

```cpp
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Task = Robotics::Task;


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Modified()
		.Revolute(0.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
		.Revolute(0.5f, 0.0f, 0.0f, 0.0f)
		.InverseKinematics(Task::position, 20, 0.05f);
}>;


void Tick(Planar& planar, ColumnVector<3, float>& q, const Matrix<4, 4, float>& goal) {
	planar.SetDamping(0.05f);
	const ResultStatus status = planar.Solve(goal, q, 5);
	(void)status;
}
```

## Smallest and largest

Smallest: two revolute joints in the standard convention, forward kinematics and Jacobian at one configuration.

```cpp
#include <Utilities/Math/Robotics/Arm/Arm.h>


using Planar = Robotics::Arm<+[] {
	return Robotics::ArmBuilder<float>()
		.Standard()
		.Revolute(1.0f, 0.0f, 0.0f, 0.0f)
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

Turns on: two revolute joints, the Jacobian of the tip; each link is one metre. Without the inverse kinematics it has no `Solve`,
`SetDamping` or limits, so it costs the forward kinematics and the Jacobian only. At `q = (0.1, 0.2)` the tip is
`(cos(2 pi 0.1) + cos(2 pi 0.3), sin(2 pi 0.1) + sin(2 pi 0.3))`.

The same planar arm in the modified convention, for comparison: it needs a third row, since its last frame sits on the last joint axis
(the tip is on the third frame, which is the second link). The `Planar` of the inverse kinematics example below is that form.

## Standard and modified

Tx(a) and Rx(alpha) about the same x axis commute, so the standard product `S_1 ... S_N` is the modified product of `N + 1` rows (a
derivation of this track, from the two transforms above):

- row 1: `(a = 0, alpha = 0, d = d_1, theta = theta_1)`;
- row `j`, for `j = 2 .. N`: `(a = a_{j-1}, alpha = alpha_{j-1}, d = d_j, theta = theta_j)`;
- row `N + 1`: `(a = a_N, alpha = alpha_N, d = 0, theta = 0)`, with its variable fixed at zero.

A standard chain and this regrouped modified table give the same pose at the same variables (the last at zero), and the same first `N`
Jacobian columns, since each joint is the same line in the base frame. The test `TestArmStandard` checks both on a three-joint chain.

## Tests

`Robotics/.test/TestArm.cpp`: the planar arm at q = 0 (the pose derived by hand: tip at (1.5, 0, 0), identity rotation), at the closed
form for a generic configuration in double and float, at a base rotation of a quarter turn, and the Jacobian against the closed form and
against central differences (bound 1e-8, derived in the test comment).

`Robotics/.test/TestArmTable.cpp`: the six-joint arm of Armstrong, Khatib and Burdick (1986), Table A1, with the rows of the table in turns.
The pose at q = 0 (tip at (0.4115, 0.1501, 0.4331) m, identity rotation) and at a quarter turn of the base are derived by hand from the
table in the test comment. The paper gives no pose, so these values are derived in this track and are not read from the source. A
geometric check needs no pose: the wrist centre is at the same distance from the axis of joint 2 at two base angles. The Jacobian is
checked against central differences (bound 1e-8, derived in the test comment).

`Robotics/.test/TestArmIk.cpp`: the position task and the pose task on the planar arm converge to a reachable target within 20 steps
(the tolerance of the arm, and the factor per step derived in the test comment); the damping bound `|dq| <= |e| / (2 lambda)` near the
straight arm; the step limit (the largest change is the limit, and the step is scaled); the joint limits (an unreachable target keeps the
joint in its limits, and the status is `inProgress`); the refusals (a negative damping, a step limit that is not positive, a lower limit
above the upper one, an index out of range, a step count above the maximum, and `lambda = 0` at the straight arm, which is `singular`);
the float form; and the owner's largest configuration on a pose from a nearby start.

Teeth (each was run and reverted): dropping the `lambda^2` term from the matrix fails the damping test (the singular configuration no
longer factors); removing the joint clamp fails the joint limit test; swapping the order of the orientation error's quaternion product
fails the pose test. `TestArm` and `TestArmTable` also fail on the revolute column without its `2 pi` factor and on the sign of the
twist in the transform.

`Robotics/.test/TestArmStandard.cpp`: the standard planar two-link arm against the closed form (both conventions: the modified one with its
third row), one standard row at `q = 0` against the matrix of its transform by hand, and the regrouping of a three-joint standard chain
against the four-row modified table, in the pose and in the Jacobian (bound 1e-12 each). Teeth (each run and reverted): the rotation
entry without `cos(alpha)` fails 13 checks; the Jacobian taken from the frame after the joint, instead of the one before, fails 18.

Compile-fail snippets (`.test/BuilderErrors`): no convention; both conventions; seven joints; `StepLimit` without `InverseKinematics`;
`SetDamping` without `InverseKinematics`.

## Cost

Measured by the robotics size probes (`.test/size`, `-Os`, the text of the linked image minus the baseline; the RAM is zero for every
arm). Cortex-M4 has the single-precision FPU: the smallest is the two-joint forward kinematics, the typical is the planar arm with the
position inverse kinematics (single precision), and the largest is the owner's configuration with every module, the double-precision
pose inverse kinematics.

| Configuration | Cortex-M4 text (bytes) | Cortex-M0+ text (bytes) |
|---|---|---|
| Smallest (two joints, standard, forward kinematics and Jacobian) | 1284 | 3340 |
| Typical (three joints, position inverse kinematics, float) | 2200 | 5176 |
| Largest (six joints, limits, pose inverse kinematics, step limit, double) | 14912 | 20828 |

## Notes

- The standard convention's source is the one of the Sources section (the lecture's pages 14 and 15); the other sources listed in the
  track's notes were not read and are not cited.
- The tolerances are compile-time constants (`1e-5`); the damping is run-time (`SetDamping`).
- The Jacobian's angular rows are in turns per turn; a program that needs radians multiplies them by `2 pi`. The task error's orientation
  is in turns for the same reason.
