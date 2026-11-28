# Profile

`Common/Utilities/Math/Motion/Profile.h`: the selector of the three profiles. A `ProfileBuilder` configuration names the profile: `Retarget` gives `OnlineTrajectory` (OnlineTrajectory.md), a `Jerk` gives `SCurveProfile` (SCurveProfile.md), and neither gives `TrapezoidalProfile` (TrapezoidalProfile.md). Only the chosen class is instantiated, so the others add no code to the image.

```cpp
#include <Utilities/Math/Motion/Profile.h>
```

---

## Use

```cpp
#include <Utilities/Math/Motion/Profile.h>


using Move = Motion::Profile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;


void Run() {
	Move move;
	move.Plan(0.0f, 10.0f);
	while (!move.Done()) {
		move.Step(0.001f);
	}
}
```

The selected class has the methods of that class. A `Profile` built without `Jerk` has no `SetJerkLimit`, and one built with `Retarget` has no `Plan`.

---

## Selection

| Builder | Class | Methods of the class |
|---|---|---|
| `Velocity`, `Acceleration` | `TrapezoidalProfile` | `Plan`, `Step`, `Position`, `Velocity`, `Acceleration`, `Done`, `Duration`, `Phases`, the velocity and acceleration setters |
| `Velocity`, `Acceleration`, `Jerk` | `SCurveProfile` | as the trapezoid, with `SetJerkLimit` |
| `Velocity`, `Acceleration`, `Jerk`, `Retarget` | `OnlineTrajectory` | `Reset`, `SetTarget`, `Step`, `Position`, `Velocity`, `Acceleration`, `Done`, the three setters |

The builder rules are those of the classes. A `Retarget` without `Jerk` is refused, and so is a `Jerk` on a trapezoid named directly; the message names the class to use.

```cpp
#include <Utilities/Math/Motion/Profile.h>


// Selects the S-curve: the same builder with a jerk limit.
using Curve = Motion::Profile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;


void Setters() {
	Curve move;
	move.SetJerkLimit(10.0f);
	move.SetVelocityLimit(1.0f);
}
```

---

## Number types

The builder fixes the number type: `ProfileBuilder<float>`, `ProfileBuilder<double>` or `ProfileBuilder<IQ<Q>>`. Each class keeps its planning in the setup type, which is `float` for an IQ, so the numbers of the planned move are the setup type's, and the stored values are `T`.

```cpp
#include <Utilities/Math/Motion/Profile.h>
#include <Utilities/Math/IQMath/IQ.h>


using Move = Motion::Profile<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(4.0f)).Jerk(IQ<24>(20.0f));
}>;


void Run() {
	Move move;
	move.Plan(IQ<24>(0.0f), IQ<24>(10.0f));
	move.Step(IQ<24>::FromFloat(0.001f));
}
```

---

## Members, each in a compiled example

```cpp
#include <Utilities/Math/Motion/Profile.h>


using Move = Motion::Profile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


void Members() {
	Move move;
	move.SetVelocityLimit(2.0f);
	move.SetAccelerationLimit(4.0f);
	move.Plan(0.0f, 1.0f);
	move.Step(0.001f);
	float position = move.Position();
	bool done = move.Done();
	static_cast<void>(position);
	static_cast<void>(done);
}
```
