# SCurveProfile

`Common/Utilities/Math/Motion/SCurveProfile.h`: a rest-to-rest move with a velocity, an acceleration and a jerk limit. The acceleration rises and falls at the jerk limit, so the jerk is bounded at every tick and the acceleration is continuous. The move has seven segments, and its reduced cases drop the cruise, the holds or both. `TrapezoidalProfile` (TrapezoidalProfile.md) has no jerk limit; `Profile` (Profile.md) picks the class from the builder.

```cpp
#include <Utilities/Math/Motion/SCurveProfile.h>
```

---

## Configuration

The configuration is a captureless lambda that returns a `ProfileBuilder`.

| Builder member | Does |
|---|---|
| `ProfileBuilder<T>()` | An empty configuration. `T` is `RealType` |
| `Velocity(limit)` | The velocity limit. Required |
| `Acceleration(limit)` | The acceleration limit. Required |
| `Jerk(limit)` | The jerk limit. Required for this class |

An `SCurveProfile` refuses a builder without `Jerk`, and a builder with `Retarget`.

```cpp
#include <Utilities/Math/Motion/SCurveProfile.h>


using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;


Move move;
```

---

## Use

```cpp
#include <Utilities/Math/Motion/SCurveProfile.h>


using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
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

`Phases()` gives the segment times of the planned move: `jerk` (each of the four jerk segments), `hold` (each of the two holds) and `cruise`. `Duration()` is the total.

```cpp
#include <Utilities/Math/Motion/SCurveProfile.h>


using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(3.0f).Acceleration(2.0f).Jerk(10.0f);
}>;


void Times() {
	Move move;
	move.Plan(0.0f, 10.0f);
	Move::PhaseTimes times = move.Phases();
	// times.jerk is 0.2 s, times.hold is 1.3 s, times.cruise is 10 / 3 - 1.7 s; Duration() is 10 / 3 + 1.7 s.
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
| `Phases()` | `PhaseTimes` with `jerk`, `hold` and `cruise`, in seconds |
| `SetVelocityLimit(limit)` | Sets the velocity limit of the next `Plan` |
| `SetAccelerationLimit(limit)` | Sets the acceleration limit of the next `Plan` |
| `SetJerkLimit(limit)` | Sets the jerk limit of the next `Plan` |

The setters take effect at the next `Plan`.

---

## Segments

The seven segments, in order, are jerk `+j` for `t_J`, hold for `t_A`, jerk `-j` for `t_J`, cruise for `t_V`, jerk `-j` for `t_J`, hold for `t_A`, and jerk `+j` for `t_J`. The total is `4 t_J + 2 t_A + t_V`. A reduced case has a zero hold or cruise.

For a distance `D > 0`, with the velocity limit `v`, the acceleration limit `a` and the jerk limit `j`, the planner takes the first case that fits:

| Case | Condition | `t_J` | `t_A` | `t_V` | Peak | Total |
|---|---|---|---|---|---|---|
| Full | `v >= a^2/j` and `D >= v (v/a + t_J)` | `a/j` | `v/a - t_J` | `D/v - (t_A + 2 t_J)` | `v` | `D/v + v/a + a/j` |
| Velocity-limited | `v < a^2/j` and `D >= 2 v sqrt(v/j)` | `sqrt(v/j)` | 0 | `D/v - 2 t_J` | `v` | `D/v + 2 sqrt(v/j)` |
| No cruise, acceleration reached | the peak `vp >= a^2/j` | `a/j` | `vp/a - t_J` | 0 | `vp` | `2 (vp/a + t_J)` |
| No cruise, acceleration not reached | otherwise | `cbrt(D / (2j))` | 0 | 0 | `j t_J^2` | `4 t_J` |

Here `vp = 2 D / (sqrt(t_J^2 + 4 D / a) + t_J)` with `t_J = a/j`, the peak of the no-cruise case. It equals `a/2 (sqrt(t_J^2 + 4 D / a) - t_J)`, and the form with the sum has no subtraction of close values. The two formulas at each boundary give the same total. Sources: Lambrechts, Boerlage and Steinbuch, Trajectory planning and feedforward design for electromechanical motion systems, Control Engineering Practice 13(2), 2005; Biagiotti and Melchiorri, Trajectory Planning for Automatic Machines and Robots, Springer, 2008.

---

## Number types

`T` is `float`, `double` or `IQ<Q>`. The planning formulas, including the cube root, run in `float` for an IQ, so the IQ class does not call the double routines. The planned times are stored as `T`, and the segments are walked in `T` at each step.

```cpp
#include <Utilities/Math/Motion/SCurveProfile.h>
#include <Utilities/Math/IQMath/IQ.h>


using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(4.0f)).Jerk(IQ<24>(20.0f));
}>;


void Run() {
	Move move;
	move.Plan(IQ<24>(0.0f), IQ<24>(10.0f));
	move.Step(IQ<24>::FromFloat(0.001f));
}
```

---

## Cost

The linked cost of the S-curve, in bytes, from `SizeProfiles.cmake`: the image minus the baseline image. Cortex-M4 has the hard-float ABI and `-Os`.

| Row | Text | RAM |
|---|---|---|
| `m4_scurve`: `Plan`, `Step`, `Position`, `Velocity`, `Acceleration`, `Done` | 908 | 0 |
| `m0_iq_scurve`: `IQ<24>`, the planning in IQ (Cortex-M0+) | 3184 | 0 |

The RAM is the data and bss of the probe image. The float row has no RAM: its square root is `SquareRoot` (`vsqrt` on a Cortex-M4 with a single-precision FPU), and its cube root calls no state. The IQ row and the rate limiter call no library function, so their RAM is 0. The IQ row has the square root of `IQSqrt.h`, six Newton steps for the cube root and the seven-segment walk, and no float code.

---

## Members, each in a compiled example

```cpp
#include <Utilities/Math/Motion/SCurveProfile.h>


using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<float>().Velocity(2.0f).Acceleration(4.0f).Jerk(20.0f);
}>;


void Members() {
	Move move;
	move.SetVelocityLimit(2.0f);
	move.SetAccelerationLimit(4.0f);
	move.SetJerkLimit(20.0f);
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
