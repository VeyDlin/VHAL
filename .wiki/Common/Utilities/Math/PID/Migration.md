# Migrating from PidController

`PidController` is not in the library. Its options were run-time flags, so every option was in every image; the controller now takes
the options as a builder chain, and the options that are not in the chain cost nothing.

## Mapping

| `PidController` | `PID::Controller` |
|-----------------|-------------------|
| `PidController<T> pid({kp, ki, kd}, {max, min});` | `PID::Builder<T>().Proportional(kp).Integral(ki).Derivative(kd).OutputLimits(min, max).FixedRate(hz)`, as a `PID::Controller<+[] { ... }>` type |
| `pid.SetInpit({feedback, reference, frequency})` | `pid.SetFeedback(feedback).SetReference(reference).Resolve()`; the rate is the builder's `FixedRate(hz)`, or `SetSamplingFrequency(hz)` with `VariableRate()` |
| `pid.SetFeedback(feedback, frequency)` | `SetFeedback(feedback)`; the frequency is `SetSamplingFrequency(frequency)` with `VariableRate()` |
| `pid.SetCoefficients({kp, ki, kd})` | `SetProportional`, `SetIntegral`, `SetDerivative` (run time), or the builder |
| `pid.SetOuput({max, min, inversion})` | `SetOutputLimits(min, max)` (run time) or `OutputLimits(min, max)`; inversion is `Inverted()` |
| `pid.SetIntegratorLimit({enable, max, min})` | `IntegratorLimits(min, max)` and `SetIntegratorLimits(min, max)`; a disabled limit is a limit beyond the range of the values |
| `pid.SetRoll({enable, maxInput, minInput})` | `CyclicInput(min, max)` (in the builder; the range is fixed) |
| `pid.SetRollDeadZone({enable, throughConnection, start, end})` | `DeadZone(start, end)`, or `DeadZoneClamped(start, end)` for `throughConnection` |
| `pid.SetFilter({enable, backSaturation, derivative})` | `DerivativeFilter(n)` for `derivative` (N, the corner in hertz); `BackCalculation(kb)` for `backSaturation` (see the difference below) |
| `pid.SetStabilizedEvent({...})` and `SetStabilizedEventHandle` | `Settled(min, max, seconds)`, `SetSettledHandler`, `SetSettledBand` (the time is in seconds, not milliseconds) |
| `pid.SetDestabilizedEvent({...})` and `SetDestabilizedEventHandle` | `Unsettled(min, max, seconds)`, `SetUnsettledHandler`, `SetUnsettledBand` |
| `pid.SetFrozen(bool)` | `Freezable()` and `SetFrozen(bool)` |
| `pid.SetPidOutputValue(v)` | `Tracking()` and `SetTracking(true, v)`; the integral follows the value, which the PidController setter did not do |
| `pid.Get()` | `Get()` (const) |
| `pid.GetLastError()` | `TrackError()` and `GetLastError()` |
| `pid.Resolve()`, `pid.Reset()` | `Resolve()`, `Reset()` |
| `std::function<void(PidController&)>` | `PID::Controller::Handler`, a `Callback::Delegate<void(Controller&)>`, from `Handler::Bind<&Function>()` |

## Migrated example

The current loop of the FOC example, with the same gains and limits:

```cpp
using CurrentPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(5.0f).Integral(500.0f).OutputLimits(-12.0f, 12.0f).FixedRate(20000);
}>;

void ExampleMigratedCurrentLoop() {
	CurrentPid pid;
	pid.SetFeedback(0.0f).SetReference(1.0f).Resolve();
	VHAL_CHECK_NEAR(pid.Get(), 5.025, 1e-5);
}
```

## Differences in behaviour

- Back-calculation takes the excess of the current step; the PidController filter form took the excess of the previous step. The integrator states
  of the two forms differ by one step of the back-calculation term, and the output one step later is the same in both forms. The module
  test `CheckBackCalculationOldFormDifference` shows the values.
- The derivative of a cyclic input takes the difference across the wrap. PidController took the difference of two wrapped errors, so
  a step at the crossover gave a derivative kick of a full cycle times the gain. The filtered derivative (`DerivativeFilter`) is not
  corrected at a wrap.
- The filter of PidController used forward Euler on its state; the derivative filter here is backward Euler (the `LowPassFilter` of the
  filter module). The filtered derivative differs by about `N Ts` relative.
- The integral of the PidController filter form lagged one step behind the error. The new form does not.
- With an inverted plant and a dead zone, PidController wrapped the path of the error from the inverted error. The new controller computes
  the wrapped path from the error of the plant and then inverts it.
- A sampling frequency of zero keeps the output in both classes, and a frozen controller keeps its output in both.

The golden test (`TestPidGolden.cpp`) checks the outputs and the last errors of PidController on the cases above, within
1e-4 for the cases without a derivative filter, and within the stated bound for the filter case.
