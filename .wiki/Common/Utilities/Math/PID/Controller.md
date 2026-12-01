# PID::Controller

```cpp
template<auto (*Make)()>
class PID::Controller;
```

`Make` is a function (usually a captureless lambda with `+`) that returns a `PID::Builder`. The controller has a member, or a setter, only
for the modules of that builder.

## Per-step calls

| Member | Returns | Notes |
|--------|---------|-------|
| `SetReference(Type)` | `Controller&` | The reference. A dead zone moves a reference inside it to the nearer edge (`DeadZone`) or holds it at the edge (`DeadZoneClamped`). |
| `SetFeedback(Type)` | `Controller&` | The measured value. |
| `Resolve()` | `Controller&` | One step. A frozen controller (`Freezable`) and a variable rate of zero keep their output and state. |
| `Get() const` | `Type` | The output. |
| `GetLastError() const` | `Type` | The error of the last step, with the sign of the controller (`TrackError` only). |
| `Reset()` | `Controller&` | Clears the integrator, the derivative and filter state, the velocity history and the output. |

```cpp
#include <Utilities/Math/PID/Controller.h>

using Tuned = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(1.0f)
		.Derivative(0.0f)
		.OutputLimits(-10.0f, 10.0f)
		.IntegratorLimits(-5.0f, 5.0f)
		.FixedRate(1000);
}>;

void ExampleRunTimeSetters() {
	Tuned tuned;
	tuned.SetProportional(2.0f);
	tuned.SetIntegral(0.5f);
	tuned.SetDerivative(0.1f);
	VHAL_CHECK(tuned.TrySetProportional(2.0f) == ResultStatus::ok);
	tuned.SetOutputLimits(-4.0f, 4.0f).SetIntegratorLimits(-1.0f, 1.0f);
	tuned.SetReference(3.0f).SetFeedback(0.0f).Resolve();
	VHAL_CHECK_NEAR(tuned.Get(), 4.0, 1e-6);

	tuned.Reset();
	VHAL_CHECK_NEAR(tuned.Get(), 0.0, 1e-6);

	tuned.Level<0>().SetFeedback(0.0f);
	VHAL_CHECK_NEAR(Tuned::FixedRate(), 1000.0, 1e-6);
	static_assert(Tuned::Has<PID::Tag::Integral>);
	static_assert(!Tuned::Has<PID::Tag::Freezable>);
}
```

## Run-time setters

A value that the application tunes at run time has a setter. The builder gives the initial value. A setter of a module that is not in the
builder is not callable.

| Setter | Module | Notes |
|--------|--------|-------|
| `SetProportional(Type)`, `SetDerivative(Type)` | `Proportional`, `Derivative` | Not declared with a `GainSchedule`: the table gives the gains. |
| `ResultStatus TrySetProportional(F kp)` | `Proportional` | Not declared with a `GainSchedule`. A value a number type cannot hold is `outOfRange`, and the gain stays. `CheckProportional(F kp)` gives the same answer without setting. |
| `ResultStatus SetIntegral(F ki)` | `Integral` | Not declared with a `GainSchedule`. With a fixed rate the stored coefficient `ki Ts` is formed in the real type of the setup: `outOfRange` when it does not fit the number type, and the old gain stays. A variable rate stores `ki` and multiplies it by the step time at each call. |
| `SetOutputLimits(Type min, Type max)` | `OutputLimits` | |
| `SetIntegratorLimits(Type min, Type max)` | `IntegratorLimits` | |
| `SetFeedforward(Type)` | `Feedforward` | Added to the sum of the terms. |
| `ResultStatus SetBackCalculation(F kb)` | `BackCalculation` | Sets the gain. `outOfRange` when `kb` does not fit the number type, `invalidParameter` when `kb Ts` is outside `(0, 2)`. The old gain stays on a refusal. |
| `ResultStatus SetDerivative(F kd)` | `Derivative` | With a `DerivativeFilter`, `outOfRange` when `kd N / (1 + N Ts)` does not fit the number type; the old gain stays. |
| `ResultStatus SetScheduleValue(F x)` | `GainSchedule` | The schedule value that selects the gains. With a `DerivativeFilter`, `outOfRange` when the row's coefficient does not fit. |
| `ResultStatus SetSamplingFrequency(uint32 hertz)` | `VariableRate` | A rate of zero is `invalidParameter`: a loop stops with `Freezable` (`SetFrozen`), not with a rate. `outOfRange` for a period that is below one LSB of an IQ type (it would be zero in the type), and for a rate at which the filter's coefficient does not fit; `invalidParameter` for a rate at which `kb Ts` reaches 2. A refused rate leaves the rate as it was. |
| `SetTracking(bool active, Type value)` | `Tracking` | While active, the output is `value`. |
| `SetSettledHandler(Handler)`, `SetUnsettledHandler(Handler)` | `Settled`, `Unsettled` | Handlers are `Controller::Handler`, a `Callback::Delegate`. |
| `SetSettledBand(Type min, Type max, Type seconds)` | `Settled` | The error inside the band for the hold time. |
| `SetUnsettledBand(Type min, Type max, Type seconds)` | `Unsettled` | The error outside the band for the hold time. |
| `SetFrozen(bool)` | `Freezable` | |

A setter returns the controller, so the calls chain:

```cpp
using Loop = PID::Controller<+[] {
	return PID::Builder<float>()
		.DerivativeFilter(50.0f)
		.DerivativeOnMeasurement()
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(50.0f)
		.IntegratorLimits(-5.0f, 5.0f)
		.BackCalculation(0.5f)
		.Feedforward()
		.Inverted()
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.Tracking()
		.Settled(-0.1f, 0.1f, 0.5f)
		.Unsettled(-0.5f, 0.5f, 0.3f)
		.GainSchedule(PID::Table<float, 3>{{
			{0.0f, 1.0f, 0.1f, 0.0f},
			{50.0f, 2.0f, 0.2f, 0.0f},
			{100.0f, 3.0f, 0.3f, 0.0f}
		}})
		.VariableRate()
		.Freezable()
		.TrackError();
}>;

int loopSettledCalls = 0;


void OnLoopSettled(Loop& self) {
	(void)self;
	loopSettledCalls++;
}


void ExampleLargestConfiguration() {
	loopSettledCalls = 0;

	Loop loop;
	loop.SetSettledHandler(Loop::Handler::Bind<&OnLoopSettled>());
	loop.SetFeedforward(0.0f);
	VHAL_CHECK(loop.SetScheduleValue(40.0f) == ResultStatus::ok);
	VHAL_CHECK(loop.SetSamplingFrequency(1000) == ResultStatus::ok);
	loop.SetOutputLimits(-10.0f, 10.0f).SetIntegratorLimits(-5.0f, 5.0f);
	loop.SetTracking(false, 0.0f).SetFrozen(false);
	loop.SetSettledBand(-0.1f, 0.1f, 0.5f).SetUnsettledBand(-0.5f, 0.5f, 0.3f);
	loop.SetFeedback(0.0f).SetReference(0.0f).Resolve();
	VHAL_CHECK_NEAR(loop.GetLastError(), 0.0, 1e-6);
	VHAL_CHECK_EQ(loopSettledCalls, 0);
}
```

## Events

`Settled` fires once when the error has stayed inside its band for the hold time, and again only after the error has left the band.
`Unsettled` fires once when the error has stayed outside its band for the hold time, and again only after it has come back inside.
The handler receives the controller:

```cpp
using Settling = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Settled(-0.1f, 0.1f, 0.0055f)
		.Unsettled(-0.5f, 0.5f, 0.0025f)
		.FixedRate(1000);
}>;

int settledCalls = 0;
int unsettledCalls = 0;


void OnSettled(Settling& self) {
	(void)self;
	settledCalls++;
}


void OnUnsettled(Settling& self) {
	(void)self;
	unsettledCalls++;
}


void ExampleSettledEvents() {
	settledCalls = 0;
	unsettledCalls = 0;

	Settling settling;
	settling.SetSettledHandler(Settling::Handler::Bind<&OnSettled>());
	settling.SetUnsettledHandler(Settling::Handler::Bind<&OnUnsettled>());
	settling.SetSettledBand(-0.1f, 0.1f, 0.0055f).SetUnsettledBand(-0.5f, 0.5f, 0.0025f);

	for (int step = 0; step < 10; ++step) {
		settling.SetReference(0.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(settledCalls, 1);
	VHAL_CHECK_EQ(unsettledCalls, 0);

	for (int step = 0; step < 5; ++step) {
		settling.SetReference(1.0f).SetFeedback(0.0f).Resolve();
	}
	VHAL_CHECK_EQ(unsettledCalls, 1);
}
```

## Levels

`Level<0>()` returns the controller itself. A cascade (see [Cascade](Cascade.md)) numbers its levels from the outside, and the same call
returns a level of the cascade.

## Compile-time constants

`FixedRate()` returns the sampling rate of a fixed-rate controller in hertz, and zero for a variable rate. `Has<Tag>` tells whether the
controller holds a module; the tags are the module names of [Builder](Builder.md) in the `PID::Tag` namespace.

```cpp
static_assert(Tuned::Has<PID::Tag::Integral>);
static_assert(!Tuned::Has<PID::Tag::Freezable>);
```

## Discrete form

With sampling time `Ts` (the reciprocal of the rate), reference `r`, feedback `y`, error `e = r - y` (the sign is reversed for
`Inverted`), and output `u`:

- Proportional: `P = Kp (b r - y)` with set-point weight `b` (1 without `SetpointWeights`).
- Integral: `I(k) = I(k-1) + Ki e(k) Ts` (the rectangular rule), clamped by the integrator limits.
- Derivative: `D = Kd (s(k) - s(k-1)) / Ts`, with `s` the derivative source (`c r - y`, or `-y` for `DerivativeOnMeasurement`). With
  `CyclicInput`, the difference `s(k) - s(k-1)` is wrapped into half a cycle before it is used.
- Filtered derivative: `D(k) = p/(1+p) Kd (s(k) - s(k-1)) / Ts + D(k-1)/(1+p)`, with `p = N Ts`. This is a first-order low-pass of
  corner `N` (in 1/s) applied to the unfiltered derivative, discretised backward Euler. With `CyclicInput` the difference is wrapped
  first, so the result is the filter of the unwrapped signal.
- Output: `u = P + I + D + ff`, limited by `OutputLimits`, then rate-limited by `OutputRateLimit` toward the limited value.

The sources of the forms are Astrom and Hagglund, *PID Controllers: Theory, Design and Tuning*, 2nd ed., ISA 1995.
