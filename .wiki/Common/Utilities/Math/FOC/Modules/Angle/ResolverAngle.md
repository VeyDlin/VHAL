# ResolverAngle

The angle source of a loop with a resolver: the encoder counts are turned into the mechanical angle by the block `Resolver.h`, and the
electrical angle is taken from it with the pole pairs, as [AbsoluteSensor](AbsoluteSensor.md) does.
Header: `Common/Utilities/Math/FOC/Modules/Angle/ResolverAngle.h`.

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
  turn. A count is `1 / stepsPerTurn` of a turn. Both are at least 1. For IQ<Q> the pole pairs must be below `2^(31 - Q)`.
  The resolver scale is `2^30 / stepsPerTurn` in Q30 turns per count, rounded down: a power-of-two count per turn is exact.
  It is an angle source, so a loop has one `ResolverAngle` or one `AbsoluteSensor`, not both.

## Setters

- `SetRaw(int32 counts)` on the loop: the raw encoder count of the resolver, any 32-bit value. The next `Resolve` reads it. A count
  above one turn, or a negative count, is read as the angle it gives: the count wraps at the number of steps per turn.
- `Zero(turns)` on the builder: the mechanical angle at electrical angle zero, in turns, as for `AbsoluteSensor`. It is the initial
  value, and zero when `Zero` is absent. It is converted to the number type at build time.
- `SetZeroOffset(T turns)` on the loop: declared when `Zero` is in the chain. It returns
  `ResultStatus`: `ok`, or `invalidParameter` for a NaN or an infinity, which keeps the previous zero.

## Equation

`mechanical = (count mod stepsPerTurn) / stepsPerTurn` in turns, and `theta = wrap((mechanical - zero) * pole pairs)`, the electrical
angle in turns in [0, 1). The mechanical angle is the resolver's Q24 value converted to the number type: a shift for IQ, a division
by 2^24 for float (exact).
