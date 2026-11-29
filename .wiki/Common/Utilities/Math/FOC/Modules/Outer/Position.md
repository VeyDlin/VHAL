# Position

The position loop: a position PI whose output is the speed reference of [SpeedLoop](SpeedLoop.md) or [SpeedScale](SpeedScale.md).
The mechanical angle is read from the absolute source of the loop at every tick, and the controller runs once per `ratio` ticks.
Header: `Common/Utilities/Math/FOC/Modules/Outer/Position.h`. It needs an absolute source (`AbsoluteSensor` or `ResolverAngle`) and a
speed module.

```cpp
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Result/ResultStatus.h>

// The single-turn form: CyclicInput takes the short way across the turn. The output is in mechanical turns per second.
using PositionPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(3.0f).Integral(0.2f).CyclicInput(0.0f, 1.0f).OutputLimits(-0.5f, 0.5f).IntegratorLimits(-0.5f, 0.5f).FixedRate(1024);
}>;

// The rate of the speed controller is the loop's tick rate divided by its period (4 ticks): 16384 / 4.
using SpeedPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).Integral(10.0f).OutputLimits(-0.2f, 0.2f).IntegratorLimits(-0.2f, 0.2f).FixedRate(4096);
}>;

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm()
		.template Position<PositionPid>(4).template SpeedScale<SpeedPid>(4);
}>;

Servo servo;

void Step(float mechanical, float target) {
	servo.SetMechanicalAngle(mechanical).Resolve();
	if (servo.SetPositionReference(target) != ResultStatus::ok) {
		return; // refused: the previous reference stays
	}
}
```

## Methods

- `Position<PositionController>(uint32 ratio)`: adds the position loop with its controller, given as a type. The controller is a
  `PID::Controller` of the loop's number type with a fixed rate. A `ratio` of zero is refused. The loop needs a speed module,
  `SpeedLoop` or `SpeedScale`, and a loop has one position module.

## Setters

- `SetPositionReference(F turns)`: the position reference in mechanical turns. It returns `ResultStatus`. With `CyclicInput` the
  reference is in `[0, 1)`: a value outside it is `invalidParameter`. NaN or infinity is `invalidParameter`. A value beyond the range
  of the number type is `outOfRange`. A refused value keeps the previous reference.

## The two forms

With `CyclicInput` on the controller, the feedback is the single-turn angle in `[0, 1)`, and the controller takes the short way across the
turn: a reference of 0.95 from an angle of 0.05 is an error of -0.1 turn. This is the form of a servo loop.

Without it, the feedback is the multi-turn position: a count of whole turns, kept as an integer, plus the fraction of the turn. The count
goes up when the fraction wraps forward past 1 and down when it wraps backward past 0, so a shaft that turns several times is followed.
Each change of the fraction is taken as the shorter way round (less than half a turn per tick); a faster change is not followed.

For an IQ the count is limited to the whole turns the number type holds (127 in IQ<24>). At that limit the count stops, and the tick after
it gives the zero vector (the `Finite` check reads the flag of the previous tick).

## Behaviour

The measurement runs at every tick. At the end of each period the controller runs on the feedback, and its output is written to the
speed module as its reference: multiplied by the pole pairs of the absolute source (mechanical to electrical turns per second) and
divided by the speed controller's `FixedRate` (turns per period). For an IQ this is integer arithmetic on the raw value, truncated
toward zero to the raw LSB; the quotient must fit the raw range of the type.

A reference that does not fit is refused: the speed module keeps its previous reference, and the status of that refusal is read with
`SpeedReferenceStatus()` on the loop. It is `outOfRange` when the electrical speed per period does not fit the number type (an IQ<24>
holds 128 turns per period, so the output is refused beyond 128 times the rate divided by the pole pairs, in turns per second; a float
whose product with the pole pairs is infinite is refused the same way), `outOfRange` also at a count at its limit (the period is not run and
the speed reference is not refreshed), `invalidParameter` for NaN or an infinite output, and `ok` otherwise and before the first period.
The status is updated at each period end, so read it after the tick that you want to check.

The count starts at zero at the first tick: the multi-turn position is relative to the power-on angle, not to a zero of the sensor. The
first tick only sets the previous fraction, so a shaft that is already past a wrap at power-on is counted from there.

## Equation

With the feedback `y` and the reference `r` in mechanical turns, the controller's error is `r - y` (wrapped to half a turn with CyclicInput),
and the output is `u = PI(e)` in mechanical turns per second. The speed reference is electrical: with `p` pole pairs of the absolute
source, the speed reference per period of the speed controller is `p u / f`, with `f` the rate of the speed controller (its FixedRate).
The count is the number of wraps `n` of the fraction, so `y = n + fraction` in the multi-turn form.
