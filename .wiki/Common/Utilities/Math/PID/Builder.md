# PID::Builder

```cpp
template<typename Type, typename ScheduleT = PID::NoTable, typename... Tags>
class PID::Builder;
```

`Builder<float>()` starts a chain. Each module method returns the builder with the module added; the builder's type is the list of its
modules (`Tags...`), and `ScheduleT` is the gain table of `GainSchedule`. A module method takes a float literal, converted to the number
type. Each module is given once.

## Rules

The rules are checked on the finished chain, so the modules may come in any order.

| Rule | Message |
|------|---------|
| One sampling rate: `FixedRate` or `VariableRate` | `PID: choose one sampling rate: FixedRate(hz) or VariableRate()` |
| `DeadZone`, `DeadZoneClamped` need `CyclicInput` | `PID: DeadZone needs CyclicInput(min, max)` |
| One dead-zone form | `PID: choose one dead zone form: DeadZone or DeadZoneClamped` |
| `IntegratorLimits`, `ConditionalIntegration`, `BackCalculation` need `Integral` | `PID: IntegratorLimits needs Integral` |
| One anti-windup method: `ConditionalIntegration` or `BackCalculation` | `PID: choose one anti-windup method: ConditionalIntegration or BackCalculation` |
| `ConditionalIntegration` and `BackCalculation` need `OutputLimits` | `PID: ConditionalIntegration needs OutputLimits`, `PID: BackCalculation needs OutputLimits` |
| `BackCalculation` gain below `2 / Ts` at a fixed rate | `PID: BackCalculation gain must be below 2 / Ts` |
| `DerivativeFilter`, `DerivativeOnMeasurement` need `Derivative` | `PID: DerivativeFilter needs Derivative` |
| `SetpointWeights` needs `Proportional` | `PID: SetpointWeights needs Proportional` |
| `GainSchedule` replaces `Proportional`, `Integral` and `Derivative` | `PID: GainSchedule replaces Proportional: remove the Proportional call` (and so on) |
| `SetpointWeights` is refused with `CyclicInput` | `PID: SetpointWeights is refused with CyclicInput: remove one of them` |
| `OutputRateLimit` needs `OutputLimits` | `PID: OutputRateLimit needs OutputLimits` |
| `Velocity` takes no integrator limits, anti-windup, `Tracking`, `Feedforward`, `DerivativeFilter`, `DerivativeOnMeasurement`, `CyclicInput` or `SetpointWeights` | `PID: Velocity has no Tracking: remove it` (and so on) |
| `CyclicInput` range, its span and twice its span fit the number type | `PID: CyclicInput range is beyond the range of the number type` (and the span, and the doubled span) |
| Every gain, limit, band, rate, time and filter corner fits the number type | `PID: Integral gain is beyond the range of the number type` (and so on, one message per constant) |

A module given twice, a minimum above its maximum, and a rate of zero are refused in the call.

## Modules

### Proportional, Integral, Derivative

`Proportional(kp)`, `Integral(ki)`, `Derivative(kd)`. The terms are `Kp e`, `Ki` times the running integral of `e`, and `Kd` times the
difference of the derivative source over `Ts`. A `GainSchedule` gives the gains (see [GainTable](GainTable.md)).

### DerivativeFilter, DerivativeOnMeasurement

`DerivativeFilter(n)` filters the derivative with a first-order low-pass of corner `n` in 1/s (a time constant of `1 / n` seconds), so a step of
the error gives a derivative that decays as `alpha^k` with `alpha = 1 / (1 + n Ts)`. The stored gain is `Kd n / (1 + n Ts)`, and the
change of the source is multiplied by it alone (no `Kd change / Ts` is formed). On `iq`, that gain and the change must each fit the
number type: with `iq24` at 1 kHz and `n = 50`, `Kd = 0.5` gives a gain of 23.8, and a change of the source of up to 5.3 (128 / 23.8) keeps
the term within the range; a larger change saturates it. A constant whose gain does not fit is refused at compile time; with a variable
rate the gain is checked when the rate or the gain is set. `DerivativeOnMeasurement()` differentiates the feedback with the sign reversed.

```cpp
using Filtered = PID::Controller<+[] {
	return PID::Builder<float>()
		.Derivative(0.5f)
		.DerivativeFilter(50.0f)
		.FixedRate(1000);
}>;

using OnMeasurement = PID::Controller<+[] {
	return PID::Builder<float>()
		.Derivative(0.5f)
		.DerivativeOnMeasurement()
		.FixedRate(1000);
}>;

void ExampleDerivatives() {
	Filtered filtered;
	filtered.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(filtered.Get(), 23.8095, 1e-3);

	OnMeasurement onMeasurement;
	onMeasurement.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(onMeasurement.Get(), 0.0, 1e-6);
}
```

### SetpointWeights

`SetpointWeights(b, c)`: the proportional term is `Kp (b r - y)`, and the derivative source is `c r - y`. A weight of 1 is the plain error.

```cpp
using Weighted = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(2.0f)
		.SetpointWeights(0.5f, 1.0f)
		.FixedRate(1000);
}>;

void ExampleSetpointWeights() {
	Weighted weighted;
	weighted.SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(weighted.Get(), 0.5, 1e-6);
}
```

### Integral, IntegratorLimits

`IntegratorLimits(min, max)` clamps the integral after each step. The integral of a constant error grows by `Ki e Ts` per step until it
reaches the limit.

```cpp
using Integrating = PID::Controller<+[] {
	return PID::Builder<float>()
		.Integral(1.0f)
		.IntegratorLimits(-0.2f, 0.2f)
		.FixedRate(1000);
}>;
```

### OutputLimits, OutputRateLimit, Feedforward, Inverted

`OutputLimits(min, max)` saturates the output. `OutputRateLimit(r)` moves the output by at most `r` per second toward the saturated value.
`Feedforward()` adds a value set at run time (`SetFeedforward`). `Inverted()` reverses the sign of the error: the error is feedback minus
reference, for a plant with a reversed gain.

```cpp
using Limited = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(10.0f)
		.OutputLimits(-1.0f, 1.0f)
		.Feedforward()
		.Inverted()
		.FixedRate(1000);
}>;

using Ramped = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;

void ExampleLimits() {
	// Inverted: the error is feedback minus reference, -0.75, so P = -7.5; the feedforward 0.5 gives -7, which saturates at -1.
	Limited limited;
	limited.SetFeedforward(0.5f).SetReference(1.0f).SetFeedback(0.25f).Resolve();
	VHAL_CHECK_NEAR(limited.Get(), -1.0, 1e-6);

	Ramped ramped;
	ramped.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(ramped.Get(), 0.1, 1e-6);
}
```

### ConditionalIntegration, BackCalculation

`ConditionalIntegration()` stops the integral while the output is saturated in the direction of the error. `BackCalculation(kb)` adds
`kb` times the saturation excess of the step to the integral. Both need `OutputLimits`.

The discrete pole of the integrator under back-calculation is `1 - kb Ts`. It is stable for `0 < kb Ts < 2`, and it does not oscillate
for `kb Ts <= 1`. At a fixed rate the builder refuses a gain outside `(0, 2 / Ts)`. The run-time setter `SetBackCalculation(kb)` applies
the same bound at the current rate: it returns `invalidParameter` and keeps the old gain when the bound fails, and `outOfRange` when the
value does not fit the number type. `SetSamplingFrequency` refuses (`invalidParameter`) a rate at which `kb Ts` would reach 2.

```cpp
using Conditional = PID::Controller<+[] {
	return PID::Builder<float>()
		.Integral(1000.0f)
		.OutputLimits(-1.0f, 1.0f)
		.ConditionalIntegration()
		.FixedRate(1000);
}>;

using BackCalculated = PID::Controller<+[] {
	return PID::Builder<float>()
		.Integral(1000.0f)
		.OutputLimits(-1.0f, 1.0f)
		.BackCalculation(50.0f)
		.FixedRate(1000);
}>;

void ExampleAntiWindup() {
	Conditional conditional;
	conditional.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	conditional.Resolve();
	VHAL_CHECK_NEAR(conditional.Get(), 1.0, 1e-6);

	BackCalculated backCalculated;
	backCalculated.SetReference(5.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(backCalculated.Get(), 1.0, 1e-6);

	// The integrator after one step is 5 - 50 * 0.001 * 4 = 4.8: read with the limits widened and the error zero.
	backCalculated.SetOutputLimits(-1000.0f, 1000.0f).SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(backCalculated.Get(), 4.8, 1e-4);
}
```

### Tracking, Freezable, TrackError

`Tracking()` holds the output at a value set at run time (`SetTracking`) and sets the integral so that the output does not step when
tracking ends. `Freezable()` holds the output and the state while frozen (`SetFrozen`). `TrackError()` keeps the last error for
`GetLastError`.

```cpp
using Tracked = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(1.0f)
		.Tracking()
		.Freezable()
		.TrackError()
		.FixedRate(1000);
}>;

void ExampleTrackingFreezeAndError() {
	Tracked tracked;
	tracked.SetTracking(true, 0.3f).SetReference(0.5f).SetFeedback(0.5f).Resolve();
	VHAL_CHECK_NEAR(tracked.Get(), 0.3, 1e-6);

	// Frozen: the step does not run, so the output and the last error of the tracked step (0.5 - 0.5 = 0) stay.
	tracked.SetTracking(false, 0.0f).SetFrozen(true).SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(tracked.Get(), 0.3, 1e-6);
	VHAL_CHECK_NEAR(tracked.GetLastError(), 0.0, 1e-6);
}
```

### CyclicInput, DeadZone, DeadZoneClamped

`CyclicInput(min, max)` takes the error across the wrap: the error is kept in half a cycle on either side. `DeadZone(start, end)` keeps the
path of the error out of a zone inside the cycle: a reference in the zone moves to the nearer edge, and the error goes the other way round
when its path would cross the zone. `DeadZoneClamped(start, end)` holds a reference below the zone at `start` and one above it at `end`,
and the error is not wrapped.

```cpp
using Angle = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.TrackError()
		.FixedRate(1000);
}>;

using AngleClamped = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZoneClamped(85.0f, 95.0f)
		.TrackError()
		.FixedRate(1000);
}>;

void ExampleCyclicInput() {
	Angle angle;
	angle.SetReference(10.0f).SetFeedback(350.0f).Resolve();
	VHAL_CHECK_NEAR(angle.Get(), 20.0, 1e-4);

	angle.SetReference(92.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(angle.GetLastError(), -265.0, 1e-3);

	AngleClamped clamped;
	clamped.SetReference(200.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(clamped.GetLastError(), 95.0, 1e-4);
}
```

### Settled, Unsettled

`Settled(min, max, seconds)` fires its handler once when the error has stayed inside the band for the hold time, and again after the error
has left and returned. `Unsettled(min, max, seconds)` fires once when the error has stayed outside. The bands and the hold times are set at
run time too (see [Controller](Controller.md)).

### GainSchedule, FixedRate, VariableRate

`GainSchedule(table)` takes the gains from the table at the schedule value (see [GainTable](GainTable.md)). The table gives the
proportional, integral and derivative gains, so the schedule takes the place of those three modules: a `Proportional`, `Integral` or
`Derivative` call with a schedule is refused. `FixedRate(hz)` is the sampling
rate; `VariableRate()` takes it from `SetSamplingFrequency`. A rate of zero is refused (`invalidParameter`); a controller stops with `Freezable()` and `SetFrozen(true)`.

```cpp
using Scheduled = PID::Controller<+[] {
	return PID::Builder<float>()
		.GainSchedule(PID::Table<float, 2>{{
			{0.0f, 1.0f, 0.0f, 0.0f},
			{100.0f, 3.0f, 0.0f, 0.0f}
		}})
		.VariableRate();
}>;

using Rated = PID::Controller<+[] {
	return PID::Builder<float>().Integral(1.0f).VariableRate();
}>;

void ExampleScheduleAndRate() {
	Scheduled scheduled;
	VHAL_CHECK(scheduled.SetSamplingFrequency(1000) == ResultStatus::ok);
	VHAL_CHECK(scheduled.SetScheduleValue(50.0f) == ResultStatus::ok);
	scheduled.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(scheduled.Get(), 2.0, 1e-6);

	Rated rated;
	rated.SetSamplingFrequency(500);
	for (int step = 0; step < 10; ++step) {
		rated.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_NEAR(rated.Get(), 0.02, 1e-5);
}
```

### Velocity

`Velocity()` is the incremental form: the output changes each step by `Kp (e - e1) + Ki Ts e + Kd (e - 2 e1 + e2) / Ts`, with `e1` and `e2`
the errors of the two steps before. Started from zero history it gives the same outputs as the position form without its saturation. It
takes no integrator limits, no anti-windup, no `Tracking`, no `Feedforward`, no derivative filter and no cyclic input.

```cpp
using Incremental = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(2.0f)
		.Integral(3.0f)
		.Velocity()
		.FixedRate(1000);
}>;

void ExampleVelocity() {
	Incremental incremental;
	// Five steps at an error of 0.1: the first adds 2 * 0.1 + 3 * 0.001 * 0.1 = 0.2003, and each later step adds 0.0003 (the error
	// does not change, so the proportional term adds nothing).
	for (int step = 1; step <= 5; ++step) {
		incremental.SetReference(0.1f).SetFeedback(0.0f).Resolve();
		VHAL_CHECK_NEAR(incremental.Get(), 0.2 + 0.0003 * step, 1e-6);
	}
	// The error is zero at the sixth step: the proportional term takes back 2 * 0.1, so the output is 0.2015 - 0.2 = 0.0015.
	incremental.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(incremental.Get(), 0.0015, 1e-6);
}
```
