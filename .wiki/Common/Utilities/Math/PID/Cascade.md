# PID::Cascade

```cpp
template<typename Outer, typename Inner, uint32 Ratio>
class PID::Cascade;
```

A cascade of controllers. `Outer` is one controller; `Inner` is a controller or another cascade. The outer level runs once every `Ratio`
calls of the cascade, and its output is the reference of the inner level, which runs at every call. The output of the cascade is the
output of its innermost level.

```cpp
using Drive = PID::Cascade<Position, PID::Cascade<Speed, Current, 4>, 10>;
```

This is three levels: `Level<0>()` is `Position`, `Level<1>()` is `Speed` and `Level<2>()` is `Current`. `Position` runs once every ten calls
of the drive, `Speed` once every four calls of the drive, and `Current` at every call.

## Rates

The cascade is called at the tick rate of its innermost level. The outer level of each cascade runs at the tick divided by its `Ratio`:

- A fixed-rate outer level must have that rate. The compiler checks it from the innermost fixed rate:
  `PID: the fixed rate of the outer level times Ratio is the tick of the inner levels`.
- A variable-rate level takes its rate from `SetTickFrequency(hz)`: the innermost level takes `hz`, and each outer level takes `hz / Ratio`. `SetTickFrequency` returns a `ResultStatus`: every level is checked before any is set, the first refusal is returned (a tick below `Ratio` gives the outer level a rate of zero, `invalidParameter`), and nothing is applied on a refusal. `CheckTickFrequency(hz)` gives the same answer without setting anything.
  A fixed-rate innermost level makes the tick fixed.

The outer level of a cascade is one controller; a cascade as the outer level is refused.

## Example

```cpp
#include <Utilities/Math/PID/Cascade.h>

using CascadePosition = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(3.0f)
		.Integral(0.2f)
		.Derivative(0.05f)
		.DerivativeFilter(40.0f)
		.OutputLimits(-100.0f, 100.0f)
		.CyclicInput(0.0f, 360.0f)
		.DeadZone(85.0f, 95.0f)
		.VariableRate();
}>;

using CascadeSpeed = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).Integral(10.0f).OutputLimits(-20.0f, 20.0f).VariableRate();
}>;

using CascadeCurrent = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(5.0f)
		.Integral(500.0f)
		.IntegratorLimits(-2.0f, 2.0f)
		.OutputLimits(-12.0f, 12.0f)
		.OutputRateLimit(2000.0f)
		.VariableRate();
}>;

using Drive = PID::Cascade<CascadePosition, PID::Cascade<CascadeSpeed, CascadeCurrent, 4>, 10>;

Drive drive;


void Tick(float angle, float speedRpm, float amps, float targetAngle) {
	drive.Level<0>().SetFeedback(angle);
	drive.Level<1>().SetFeedback(speedRpm);
	drive.Level<2>().SetFeedback(amps);
	drive.SetReference(targetAngle);
	drive.Resolve();
}


void ExampleCascade() {
	drive.SetTickFrequency(4000);
	// The target 90 is in the dead zone [85, 95], so the reference becomes 85; the position output 3 * 85 saturates at 100.
	Tick(0.0f, 0.0f, 0.0f, 90.0f);
	VHAL_CHECK_NEAR(drive.Level<0>().Get(), 100.0, 1e-4);
	drive.Reset();
	VHAL_CHECK_NEAR(drive.Get(), 0.0, 1e-6);
}
```

Here the tick is 4 kHz: `Current` runs at 4 kHz, `Speed` at 1 kHz and `Position` at 400 Hz. `Level<K>()` returns a level for its setters and
its getters; `SetReference` is the reference of the outermost level; `Get()` is the output of the innermost level; `Reset()` clears every
level and starts the phase again at the outer level.
