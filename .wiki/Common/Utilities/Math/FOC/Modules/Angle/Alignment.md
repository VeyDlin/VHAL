# Alignment

The rotor alignment of a loop with an absolute angle source (AbsoluteSensor or ResolverAngle). For a number of ticks the voltage vector
is held at electrical angle zero; on the last tick the zero offset of the source is set to the mechanical angle of the shaft. The shaft
settles with its electrical angle at zero, so after the procedure the zero offset is the mechanical angle at rest.
Header: `Common/Utilities/Math/FOC/Modules/Angle/Alignment.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(200).VoltageMode().SinePwm();
}>;

Servo servo;

void Start() {
	servo.StartAlignment();
}

void Tick() {
	servo.SetMechanicalAngle(0.3f).SetCommand(0.1f).Resolve();
	if (servo.IsAligned()) {
		// the zero offset is set: the loop now runs from the angle of the shaft
	}
}
```

## Methods

- `Alignment(uint32 ticks)`: the number of ticks the vector is held. At least 1. It needs an absolute angle source, `AbsoluteSensor` or
  `ResolverAngle`, and `VoltageMode`. The procedure runs once after the loop is built.

## Setters and queries

- `StartAlignment()` on the loop: the procedure runs again, from its first tick, on the next `Resolve`. The `Reset` of the loop does the
  same.
- `IsAligned()` on the loop: true when the procedure has run all its ticks, so the zero offset is set. It is declared only when
  `Alignment` is in the chain.

## Behaviour

While the procedure runs, the electrical angle is held at 0.75 turn. The voltage path puts its vector a quarter turn ahead of the
angle for a positive command, so the vector is at electrical angle zero, with the amplitude of the command. On the last tick the zero
offset is set to the mechanical angle of that tick. After the procedure the loop runs as usual, with the zero offset of the procedure.
A negative command places the vector at electrical angle 0.5 turn.

## Equation

With the held electrical angle `h = 0.75` turn and the command `u`, the duties are `0.5 + u`, `0.5 - u / 2`, `0.5 - u / 2`, the duties of
a vector of amplitude `u` at angle zero (the sine PWM of [SinePwm](../Modulation/SinePwm.md) at `alpha = -u sin(2 pi h)`,
`beta = u cos(2 pi h)`). The zero is `zero = mechanical` at the last tick.
