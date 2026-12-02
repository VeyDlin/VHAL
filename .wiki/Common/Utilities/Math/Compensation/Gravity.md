# Gravity

`Compensation::Gravity`: the gravity torque of one link about its joint, as a feedforward. The controller adds this torque to the position or torque loop's output, so the loop does not have to reject the load that gravity applies at each angle.

```cpp
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


using Gravity = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.5f, 0.1f);
}>;


float Torque(const Gravity& gravity, float angleTurns) {
	return gravity.Torque(angleTurns);
}
```

The configuration is a captureless lambda that returns a `GravityBuilder`. The number type is `float` or `double`.

## The equation

A point mass `m` at the distance `l` from the joint is pulled down by its weight `m g`. With the angle `theta` of the link measured from the horizontal, and `phi = 2 pi theta`, the horizontal distance of the mass from the joint is `l cos(phi)`. The moment of the weight about the joint is the weight times that distance:

    tau_g(theta) = m g l cos(2 pi theta)

`m` is the link mass in kg, `l` the distance from the joint to the centre of mass in m, and `g` the standard acceleration due to gravity, 9.80665 m/s^2 (980.665 cm/s^2, the value the 3rd CGPM of 1901 adopted, declaration 2, item 3, of the BIPM). The result is in N m. The angle is in turns, the loop's unit, and the cosine in turns is `TurnTrig::Cos` of `Math/TurnTrig.h`. The torque is zero when the link is vertical (a quarter turn from the horizontal) and reverses when it is past that.

## Configuration

Each module is a builder call. A module that is not called is absent from the object and from the image.

| Call | Meaning | Unit |
|---|---|---|
| `Link(mass, length)` | One link: its mass and the distance from the joint to its centre of mass. Required | kg, m; both positive |
| `Offset(torque)` | A constant torque added to the gravity torque, for a spring or a counterweight | N m |

The rules are checked on the finished builder. A compensation needs a `Link`, and the mass and the length of the link must be positive. Each message names this class.

The largest configuration adds the offset:

```cpp
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


using GravityOffset = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>()
		.Link(0.5f, 0.1f)
		.Offset(0.2f);
}>;
```

## Use

The torque is an N m value, which is fed forward to the loop that holds the link:

```cpp
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


using GravityOffset = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>()
		.Link(0.5f, 0.1f)
		.Offset(0.2f);
}>;


float Command(const GravityOffset& gravity, float angleTurns, float pidOutput) {
	const float feedforward = gravity.Torque(angleTurns);

	return feedforward + pidOutput;
}
```

## Setters

With `Offset`, the offset can be set at run time, for a counterweight that changes. `SetOffset(torque)` returns a `ResultStatus`: a NaN is `invalidParameter`, a value that does not fit the number type (an infinite value included) is `outOfRange`, and the old offset stays on a refusal. The method exists only with the `Offset` module.

```cpp
#include <Utilities/Math/Compensation/Gravity/Gravity.h>
#include <Utilities/Result/ResultStatus.h>


using GravityOffset = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>()
		.Link(0.5f, 0.1f)
		.Offset(0.2f);
}>;


ResultStatus SetCounterweight(GravityOffset& gravity, float torque) {
	return gravity.SetOffset(torque);
}
```

## Checks

The host tests check the torque against the equation above, at the angles of the quarter and half turns. The closed loop is tested on the single-link plant `Simulation/Mechanics/GravityLink.h`, whose own moment is `m g l cos(theta)` with the angle in radians. A position loop with the feedforward holds the reference, and without it the loop's equilibrium is the root of the proportional balance, which the test checks against the plant's moment.

## Size

The sizes are measured by `SizeProfiles.cmake` at `-Os`, each row the image of the probe minus the image of an entry with no block. The RAM is zero in every row: the block has no state.

| Configuration | Cortex-M4, hard float (text, bytes) | Cortex-M4, soft float (text) | Cortex-M0+ (text) |
|---|---|---|---|
| `Link(0.5f, 0.1f)` | 352 | 836 | 2444 |
| `Link(0.5f, 0.1f).Offset(0.2f)` | 360 | 848 | 2456 |

The offset adds 8 bytes of hard-float code, and 12 bytes in the soft-float rows: one add of the constant. The cosine is `TurnTrig::Cos`, and most of each row is the shared float code of `Trig.h` that it calls.
