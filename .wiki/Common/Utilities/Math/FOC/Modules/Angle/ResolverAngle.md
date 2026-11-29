# ResolverAngle

The angle source of a loop with a resolver: the encoder count is turned into the mechanical angle, and the electrical angle is taken
from it with the pole pairs, as [AbsoluteSensor](AbsoluteSensor.md) does. Header:
`Common/Utilities/Math/FOC/Modules/Angle/ResolverAngle.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().ResolverAngle(4, 4096).VoltageMode().SinePwm();
}>;

Servo servo;

void Step() {
	servo.SetRaw(1024).SetCommand(0.2f).Resolve();
}
```

## Methods

- `ResolverAngle(uint32 polePairs, uint32 stepsPerTurn)`: the pole pairs of the motor, and the steps of the resolver per mechanical
  turn. Both are at least 1, and the steps are below 2^31. The steps are a constant of the loop's configuration.
  For IQ<Q> the pole pairs must be below `2^(31 - Q)`. It is an angle source, so a loop has one `ResolverAngle` or one
  `AbsoluteSensor`, not both.

## Setters

- `SetRaw(int32 counts)` on the loop: the raw encoder count, any 32-bit value. The next `Resolve` reads it.
- `Zero(turns)` on the builder: the mechanical angle at electrical angle zero, in turns, as for `AbsoluteSensor`. It is the initial
  value. The zero field exists only in a loop with `Zero` (or `Alignment`); a loop without it carries no zero.
- `SetZeroOffset(T turns)` on the loop: declared when `Zero` is in the chain. It returns `ResultStatus`: `ok`, or `invalidParameter`
  for a NaN or an infinity, which keeps the previous zero.

## Resolution

The mechanical angle of a count is `(count mod stepsPerTurn) / stepsPerTurn` turns, so the resolution is one step, `1 / stepsPerTurn`
of a turn. A count of `stepsPerTurn` is the angle 0, and a count of several turns gives its angle within the turn. A negative count
wraps the same way. The electrical angle of one step is `polePairs / stepsPerTurn` of a turn.

## Equation

`mechanical = (count mod stepsPerTurn) / stepsPerTurn` in turns, with the remainder taken non-negative, and
`theta = wrap((mechanical - zero) * pole pairs)`, the electrical angle in turns in [0, 1). A float or double quotient rounds once; an
IQ takes the nearest raw value of its Q bits. The product with the pole pairs and the wrap are exact.
