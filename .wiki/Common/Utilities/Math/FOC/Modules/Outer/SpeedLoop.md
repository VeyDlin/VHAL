# SpeedLoop

The speed loop of the current torque path: a speed PI whose output is the q-axis current reference of [CurrentLoop](../Torque/CurrentLoop.md).
The speed is the electrical angle change of the ticks, summed over a period of `ratio` ticks, so the controller runs once per period.
Header: `Common/Utilities/Math/FOC/Modules/Outer/SpeedLoop.h`. It needs [CurrentLoop](../Torque/CurrentLoop.md).

```cpp
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Result/ResultStatus.h>

using CurrentPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.05236f).Integral(52.36f).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// The rate of the controller is the loop's tick rate divided by the period (4 ticks): 16384 / 4.
using SpeedPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).Integral(10.0f).OutputLimits(-0.2f, 0.2f).IntegratorLimits(-0.2f, 0.2f).FixedRate(4096);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<CurrentPid, CurrentPid>()
		.template SpeedLoop<SpeedPid>(4).SinePwm();
}>;

Drive drive;

void Step(float phaseA, float phaseB, float turnsPerSecond, float mechanical) {
	drive.SetMechanicalAngle(mechanical).SetPhaseCurrents(phaseA, phaseB).Resolve();
	if (drive.SetSpeedReference(turnsPerSecond) != ResultStatus::ok) {
		return; // refused: the previous reference stays
	}
}

float SpeedNow() {
	return drive.GetSpeed() * 4096.0f; // turns per second
}
```

## Methods

- `SpeedLoop<SpeedController>(uint32 ratio)`: adds the speed loop with its controller, given as a type. The controller is a
  `PID::Controller` of the loop's number type with a fixed rate: its `FixedRate` is the rate of the period, the tick rate divided by
  `ratio`. It needs `CurrentLoop`, and a loop has one speed module (SpeedLoop or [SpeedScale](SpeedScale.md)). A `ratio` of zero is
  refused, and so is a controller with `CyclicInput` (`FOC: the speed controller is not cyclic`): a speed is not an angle that wraps.
  A period whose sum (half a turn per tick at most) does not fit the number type is refused at build.

The rule of the rate: the `FixedRate` of the speed controller must equal the loop's tick rate divided by `ratio`. The loop has no tick
rate of its own, so the library cannot check this rule: a wrong `FixedRate` gives a speed in turns per second that is wrong by the same
factor, and no error is reported.

## Setters and queries

- `SetSpeedReference(F turnsPerSecond)`: the speed reference in turns per second, F a float or the number type. It is converted once,
  by the controller's `FixedRate`, to turns per period. It returns `ResultStatus`: `invalidParameter` for NaN or infinity, and
  `outOfRange` when the value does not fit the number type: an IQ<24> holds 128 turns per period, which is 128 times the controller's
  `FixedRate` turns per second (128 x 4096 = 524288 turns per second for a rate of 4096). A refused value keeps the previous
  reference.
- `GetSpeed()`: the measured speed of the last period, in turns per period. The speed in turns per second is `GetSpeed()` times the
  controller's `FixedRate`. The period unit is kept for every number type, because an IQ<24> cannot hold thousands of turns per second.

## Behaviour

At each tick the wrapped change of the electrical angle is added to the period's sum. The first tick only sets the previous angle, so
the power-on angle is not a speed. At the end of a period of `ratio` ticks the sum is the speed, the controller runs with the speed
reference, and its output is written to the iq reference of CurrentLoop, which reads it in the same tick. A value given with
`CurrentLoop::SetCurrentReference` for iq is replaced at each period. `Start()` drops the period in progress, and so does a tick that does
not step the loop (a stopped or non-finite tick): the first tick after either only sets the previous angle, and the period starts again.

The speed is electrical: with `p` pole pairs, the mechanical speed is the speed divided by `p`.

## Equation

With the wrapped changes of the electrical angle `d_k = wrap(theta_k - theta_(k-1))` (turns), the period sum `s = sum d_k` is the change
over the period, and `s` times the rate of the period is the electrical speed in turns per second. The controller error is
`e = r - s` with `r = w_ref / f` (`w_ref` the reference in turns per second, `f` the rate of the period). The PI output is the iq
reference of the per-unit current loop.

For a constant change of `0.01` turn per tick at `ratio = 4`, the period sum is `0.04` turn, and with the rate `4096` the speed is
`0.04 x 4096 = 163.84` turns per second.
