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
		// the zero offset is set, and the loop runs from the angle of the shaft
	}
}
```

## Methods

- `Alignment(uint32 ticks)`: the number of ticks the vector is held. At least 1. It needs an absolute angle source, `AbsoluteSensor` or
  `ResolverAngle`, and a torque path: `VoltageMode`, or `CurrentLoop` with the form below. The procedure runs once after the loop is built.
- `Alignment(uint32 ticks, F idCurrent)`: the current form, for a loop with [CurrentLoop](../Torque/CurrentLoop.md). The d current
  reference is `idCurrent` for the ticks of the procedure, the q current reference is zero, and the electrical angle is held at zero.
  It is refused without `CurrentLoop`, and `CurrentLoop` needs it: `FOC: Alignment in current mode needs the id current`. The value is
  range-checked against the number type.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Id = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).FixedRate(16384);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).Alignment(200, 0.5f).CurrentSense().template CurrentLoop<Id, Id>().SinePwm();
}>;

Drive drive;

void Tick(float phaseA, float phaseB, float mechanical) {
	drive.SetMechanicalAngle(mechanical).SetPhaseCurrents(phaseA, phaseB).Resolve();
}
```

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

In the current form the electrical angle is held at zero and the d current reference is the configured current, so the stator current
lies on the d axis at zero and pulls the rotor there. The q reference is zero while the procedure runs; after it the references are the
loop's own (set them with `SetCurrentReference`). The references the loop held before the procedure's first tick are restored on the
first tick after the procedure: the last held tick still uses the alignment's references. Without `SetCurrentReference`, the loop runs
with its own id reference again. The restore keeps the values of the first tick of the run (a run started while the previous one is not
yet restored keeps the values of the previous run). A `SetCurrentReference` during the procedure replaces the value the restore brings
back; one after the last tick and before the next `Resolve` cancels the restore, so the loop keeps the value set.

## Equation

With the held electrical angle `h = 0.75` turn and the command `u`, the duties are `0.5 + u`, `0.5 - u / 2`, `0.5 - u / 2`, the duties of
a vector of amplitude `u` at angle zero (the sine PWM of [SinePwm](../Modulation/SinePwm.md) at `alpha = -u sin(2 pi h)`,
`beta = u cos(2 pi h)`). The zero is `zero = mechanical` at the last tick.
