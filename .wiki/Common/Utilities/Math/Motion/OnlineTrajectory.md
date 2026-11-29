# OnlineTrajectory

`Common/Utilities/Math/Motion/OnlineTrajectory.h`: a third-order trajectory for one axis, under a velocity, an acceleration and a jerk limit. The target may change at any tick. A change plans a new move from the state the axis is in at that tick, so the velocity and the acceleration do not jump. The plan is "brake, then move". It is not time-optimal.

```cpp
#include <Utilities/Math/Motion/OnlineTrajectory.h>
```

---

## Configuration

The configuration is a captureless lambda that returns a `ProfileBuilder`. `Velocity`, `Acceleration` and `Jerk` are required. `Retarget` is what selects this class in `Profile` (Profile.md); a builder without it can still name `OnlineTrajectory` directly.

```cpp
#include <Utilities/Math/Motion/OnlineTrajectory.h>


using Axis = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f).Retarget();
}>;


Axis axis;
```

A builder without `Jerk` is refused: the message names the missing limit.

---

## Use

```cpp
#include <Utilities/Math/Motion/OnlineTrajectory.h>


using Axis = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f).Retarget();
}>;


void Run() {
	Axis axis;
	axis.Reset(0.0f);
	axis.SetTarget(10.0f);

	for (int tick = 0; tick < 1000; ++tick) {
		axis.Step(0.001f);
		float reference = axis.Position();
		float feedforward = axis.Acceleration();
		(void)reference;
		(void)feedforward;
	}
}
```

A target changed at a later tick is a call to `SetTarget` at that tick. The plan is made from the state at that tick, so the next positions continue from it.

```cpp
#include <Utilities/Math/Motion/OnlineTrajectory.h>


using Axis = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f).Retarget();
}>;


void Change() {
	Axis axis;
	axis.Reset(0.0f);
	axis.SetTarget(10.0f);
	axis.Step(1.5f);
	axis.SetTarget(-5.0f);
	axis.Step(0.001f);
}
```

A call with the target the axis already has keeps the plan, so a setpoint given at every tick does not restart the move each time.

---

## Methods

| Member | Does |
|---|---|
| `Reset(position)` | Sets the state at rest at `position`, with no motion planned |
| `SetTarget(target)` | Plans a move from the current state to `target` and returns a `ResultStatus`. The same target as the current one keeps the plan. With a non-positive limit it does nothing. An intermediate out of range of an IQ gives `outOfRange`, and the plan stays as it was |
| `Step(period)` | Advances the clock by `period`. A profile at its target stays there |
| `Position()` | The position at the clock |
| `Velocity()` | The velocity at the clock |
| `Acceleration()` | The acceleration at the clock |
| `Done()` | `true` once the plan has ended, at the target and at rest |
| `SetVelocityLimit(limit)` | Sets the velocity limit of the next `SetTarget` |
| `SetAccelerationLimit(limit)` | Sets the acceleration limit of the next `SetTarget` |
| `SetJerkLimit(limit)` | Sets the jerk limit of the next `SetTarget` |

The limit setters take effect at the next `SetTarget`, which plans from the state the profile is in. A plan made under a limit keeps that limit while it runs: a limit lowered during the motion does not brake the running plan, so the speed stays above the new limit until the next target change is made. That change plans its brake from the current state, and a start state outside the lowered limit is not brought inside it until that brake has ended. A `SetTarget` with the target the profile already has keeps the plan and applies no new limit. The test `Motion.TestOnlineTrajectory` checks a velocity limit lowered from 2 to 0.5 during a move: the speed stays within 2 while the plan runs, and after the brake of the next target change it stays within 0.5.

---

## The plan

A target change plans at most eleven segments, each a duration and a jerk of `+j`, `0` or `-j`:

1. **Zero the acceleration.** A jerk of `-sign(a) j` for `|a| / j`. After it the velocity is `v + a t0 / 2` and the position is `x + v t0 + a t0^2 / 3`.
2. **Brake to rest** from that velocity, with zero acceleration at its start and its end. The brake is the first half of the seven-segment shape of SCurveProfile.md: a jerk for `t_J`, a hold at the acceleration limit, and a jerk back. A brake from a velocity below `a^2 / j` has no hold, and its jerk time is `sqrt(v / j)`.
3. **Move from rest** to the target with the seven-segment S-curve of SCurveProfile.md, from the position where the brake ends.

The state at the clock is the walk of these segments from the state at the start of the plan. The walk takes at most eleven segment updates per call. The state at the end of the plan is the target, at rest.

The velocity and the acceleration stay within their limits at every tick, because the state at the start of a plan lies on a trajectory that respects them, and each segment does. The brake may travel past the target and then return, which is why the plan is not time-optimal.

---

## Number types

`T` is `float`, `double` or `IQ<Q>`. The plan is made in `T`: for an IQ the square roots are those of `IQSqrt.h` and the cube root is six Newton steps, so no float code is in the image. The builder limits are checked against the range of `T` at compile time, and an intermediate of a plan that leaves the range of an IQ is refused at run time (`outOfRange`). The segment times and the positions are stored as `T`. The clock sums the periods, so for a period that is not exact in `T` the clock drifts by up to half a raw value per step.

```cpp
#include <Utilities/Math/Motion/OnlineTrajectory.h>
#include <Utilities/Math/IQMath/IQ.h>


using Axis = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<IQ<24>>()
		.Velocity(IQ<24>(2.0f))
		.Acceleration(IQ<24>(4.0f))
		.Jerk(IQ<24>(20.0f))
		.Retarget();
}>;


void Run() {
	Axis axis;
	axis.Reset(IQ<24>(0.0f));
	axis.SetTarget(IQ<24>(10.0f));
	axis.Step(IQ<24>::FromFloat(0.001f));
}
```

---

## Cost

The linked cost of the online trajectory, in bytes, from `SizeProfiles.cmake`: the image minus the baseline image. Cortex-M4 has the hard-float ABI and `-Os`.

| Row | Text | RAM |
|---|---|---|
| `m4_online`: `Reset`, `SetTarget` (two targets), `Step`, `Position`, `Velocity`, `Acceleration` | 1408 | 0 |
| `m0_iq_online`: `IQ<24>`, the replanning in IQ (Cortex-M0+) | 3816 | 0 |

The RAM is the data and bss of the probe image. The float row has no RAM: its square root is `SquareRoot` (`vsqrt` on a Cortex-M4 with a single-precision FPU), and its cube root calls no state. The IQ row and the rate limiter call no library function, so their RAM is 0. The instance holds the eleven segment durations and jerk signs of a plan, its start state, its target and its limits; it is not in the image's data.

---

## Members, each in a compiled example

```cpp
#include <Utilities/Math/Motion/OnlineTrajectory.h>


using Axis = Motion::OnlineTrajectory<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f).Retarget();
}>;


void Members() {
	Axis axis;
	axis.SetVelocityLimit(2.0f);
	axis.SetAccelerationLimit(4.0f);
	axis.SetJerkLimit(20.0f);
	axis.Reset(0.0f);
	axis.SetTarget(1.0f);
	axis.Step(0.001f);
	float position = axis.Position();
	float velocity = axis.Velocity();
	float acceleration = axis.Acceleration();
	bool done = axis.Done();
	static_cast<void>(position);
	static_cast<void>(velocity);
	static_cast<void>(acceleration);
	static_cast<void>(done);
}
```
