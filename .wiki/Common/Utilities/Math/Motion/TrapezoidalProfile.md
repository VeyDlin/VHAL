# TrapezoidalProfile

`Common/Utilities/Math/Motion/TrapezoidalProfile.h`: a rest-to-rest move with a velocity limit and an acceleration limit. The velocity rises at a constant acceleration, holds at the velocity limit (the cruise) and falls at a constant deceleration. It has no jerk limit: the acceleration jumps between `+a`, `0` and `-a`. A jerk limit selects `SCurveProfile` (SCurveProfile.md). `Profile` (Profile.md) picks the class from the builder.

```cpp
#include <Utilities/Math/Motion/TrapezoidalProfile.h>
```

---

## Configuration

The configuration is a captureless lambda that returns a `ProfileBuilder`. The number type is written once, in the builder.

| Builder member | Does |
|---|---|
| `ProfileBuilder<T>()` | An empty configuration. `T` is `RealType` |
| `Velocity(limit)` | The velocity limit. Required |
| `Acceleration(limit)` | The acceleration limit. Required |

A `TrapezoidalProfile` refuses a builder with `Jerk` or `Retarget`, and a builder without `Velocity` or `Acceleration`. The message names the missing limit or the class to use.

```cpp
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


Move move;
```

---

## Use

`Plan(from, to)` sets a move from rest to rest and starts the clock at zero. `Step(period)` advances the clock. `Position()`, `Velocity()` and `Acceleration()` evaluate the state at the clock, in the direction of the move.

```cpp
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


void Run() {
	Move move;
	move.Plan(0.0f, 10.0f);

	while (!move.Done()) {
		move.Step(0.001f);
		float reference = move.Position();
		float feedforward = move.Acceleration();
		(void)reference;
		(void)feedforward;
	}
}
```

The phase times of the planned move are in `Phases()`, and their total in `Duration()`.

```cpp
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


void Times() {
	Move move;
	move.Plan(0.0f, 10.0f);
	Move::PhaseTimes times = move.Phases();
	// times.accelerate is 0.5 s, times.cruise is 4.5 s, times.decelerate is 0.5 s; Duration() is 5.5 s.
	float total = move.Duration();
	(void)times;
	(void)total;
}
```

---

## Methods

| Member | Does |
|---|---|
| `Plan(from, to)` | Plans the move, starts the clock and returns a `ResultStatus`. With a non-positive limit, or `from == to`, the profile is done at once and stays at `from`. A distance or an intermediate out of range of an IQ gives `outOfRange`, and the profile is left empty |
| `Step(period)` | Advances the clock by `period`. A done profile stays done |
| `Position()` | The position at the clock. Once the move is done it is `to`, to the rounding of the sum |
| `Velocity()` | The velocity at the clock, signed by the direction of the move |
| `Acceleration()` | The acceleration at the clock, signed by the direction of the move |
| `Done()` | `true` once the clock has reached the duration |
| `Duration()` | The duration of the planned move, in seconds |
| `Phases()` | `PhaseTimes` with `accelerate`, `cruise` and `decelerate`, in seconds |
| `SetVelocityLimit(limit)` | Sets the velocity limit of the next `Plan` |
| `SetAccelerationLimit(limit)` | Sets the acceleration limit of the next `Plan` |

The setters take effect at the next `Plan`. A running move keeps the limits it was planned with.

---

## Equations

For a move of distance `D > 0`, a velocity limit `v` and an acceleration limit `a`, the ramp distance is `d = v^2 / (2a)`:

```
D >= 2 d:   t_a = v / a,        t_v = (D - 2 d) / v,       v_peak = v
D <  2 d:   v_peak = sqrt(a D), t_a = v_peak / a,          t_v = 0
total = 2 t_a + t_v
```

The second case is a triangle: its velocity never reaches the limit. Source: Biagiotti and Melchiorri, Trajectory Planning for Automatic Machines and Robots, Springer, 2008.

---

## Number types

`T` is `float`, `double` or `IQ<Q>`. The plan is made in `float` for an IQ, and its times and peak are stored as `T`; a value beyond the range of `T` saturates. The state is evaluated in `T` at each step. The clock adds the period at each step, so for an IQ the period is rounded once to the nearest raw value: a period that is not exact in `T` shifts the clock by up to half a raw value per step.

```cpp
#include <Utilities/Math/Motion/TrapezoidalProfile.h>
#include <Utilities/Math/IQMath/IQ.h>


using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(4.0f));
}>;


void Run() {
	Move move;
	move.Plan(IQ<24>(0.0f), IQ<24>(10.0f));
	move.Step(IQ<24>::FromFloat(0.001f));
}
```

---

## Cost

The linked cost of the trapezoid, in bytes, from `SizeProfiles.cmake`: the image minus the baseline image. Cortex-M4 has the hard-float ABI and `-Os`.

| Row | Text | RAM |
|---|---|---|
| `m4_trapezoid`: `Plan`, `Step`, `Position`, `Velocity`, `Acceleration`, `Done` | 440 | 0 |
| `m0_iq_trapezoid`: `IQ<24>`, the planning in IQ (Cortex-M0+) | 2096 | 0 |

The RAM is the data and bss of the probe image. The float row has no RAM: its square root is `SquareRoot` (`vsqrt` on a Cortex-M4 with a single-precision FPU), so no C library state is linked. The IQ row and the rate limiter call no library function, so their RAM is 0. The planning takes the square root only in the triangle case, and an IQ profile takes it from `IQSqrt.h`.

---

## Members, each in a compiled example

```cpp
#include <Utilities/Math/Motion/TrapezoidalProfile.h>


using Move = Motion::TrapezoidalProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);
}>;


void Members() {
	Move move;
	move.SetVelocityLimit(2.0f);
	move.SetAccelerationLimit(4.0f);
	move.Plan(0.0f, 10.0f);
	move.Step(0.001f);
	float position = move.Position();
	float velocity = move.Velocity();
	float acceleration = move.Acceleration();
	bool done = move.Done();
	float duration = move.Duration();
	Move::PhaseTimes phases = move.Phases();
	static_cast<void>(position);
	static_cast<void>(velocity);
	static_cast<void>(acceleration);
	static_cast<void>(done);
	static_cast<void>(duration);
	static_cast<void>(phases);
}
```

The builder has the same members for the other profiles: `Velocity`, `Acceleration`, `Jerk` and `Retarget` (Profile.md), and `HasVelocity()`, `HasAcceleration()`, `HasJerk()`, `Retargets()`, `VelocityLimit()`, `AccelerationLimit()` and `JerkLimit()`, all `constexpr`.

```cpp
#include <Utilities/Math/Motion/ProfileBuilder.h>


constexpr Motion::ProfileBuilder<float> Configured = Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f);


static_assert(Configured.HasVelocity());
static_assert(Configured.HasAcceleration());
static_assert(!Configured.HasJerk());
static_assert(!Configured.Retargets());
static_assert(Configured.VelocityLimit() == 2.0f);
static_assert(Configured.AccelerationLimit() == 4.0f);
```
