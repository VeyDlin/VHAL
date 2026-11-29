# AbsoluteSensor

The angle source of a loop with an absolute sensor of the mechanical angle (a magnetic encoder that gives the position at power-up).
Header: `Common/Utilities/Math/FOC/Modules/Angle/AbsoluteSensor.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Zero(0.1f).VoltageMode().SinePwm();
}>;

Servo servo;

void Step() {
	servo.SetMechanicalAngle(0.25f).SetCommand(0.2f).Resolve();
}
```

## Methods

- `AbsoluteSensor(uint32 polePairs)`: the electrical turns per mechanical turn. At least 1. For IQ<Q> the pole pairs must be below
  `2^(31 - Q)`, so `IQ<24>` takes up to 127 pole pairs.
- `Zero(turns)`: the mechanical angle at electrical angle zero, in turns. Its value is converted to the number type at build time
  (the value must be within the range of the type). It needs `AbsoluteSensor` or `ResolverAngle`. It is the initial value of the zero. An [Alignment](Alignment.md) also sets the zero, and then the loop has the zero field even without `Zero`.

## Setter

- `SetMechanicalAngle(T turns)` on the loop: the shaft angle in turns. The loop declares it only when `AbsoluteSensor` is in the chain.
- `SetZeroOffset(T turns)` on the loop: the zero at run time, declared only when `Zero` is in the chain. It returns `ResultStatus`:
  `ok`, or `invalidParameter` for a NaN, which keeps the previous zero.

## Equation

`theta = wrap((mechanical - zero) * pole pairs)`, the electrical angle in turns in [0, 1). The wrap is `x - floor(x)` for float,
and the low bits of the raw value for IQ.
