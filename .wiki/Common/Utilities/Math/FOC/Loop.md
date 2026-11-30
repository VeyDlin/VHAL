# FOC::Loop

`FOC::Loop<Make>` is a field oriented loop whose modules are chosen by its configuration. `Make` is a captureless function that
returns a `FOC::LoopBuilder<T>` chain (see [LoopBuilder](LoopBuilder.md)). A module that is not in the chain has no code, no field
and no setter.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Smallest = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
}>;

Smallest loop;

void Isr(float mechanicalTurns, float command, float duty[3]) {
	FOC::LoopOut<float> out = loop.SetMechanicalAngle(mechanicalTurns).SetCommand(command).Resolve().Get();
	duty[0] = out.duty[0];
	duty[1] = out.duty[1];
	duty[2] = out.duty[2];
}
```

`T` is `float` or `IQ<Q, L>`. The float path calls the sine and cosine of [Trig.h](../Trig.md), or the library with the
[LibraryTrig](Modules/Option/LibraryTrig.md) option. The IQ path uses the binary-phase tables of `IQTrig.h`, with the table size `L`.

## Angles and units

Every angle is in turns: one electrical turn is 1. The mechanical angle is turns of the shaft.

The command is one unit for the whole loop: per unit of the bus voltage, whatever the torque path and the modulator. With
[BusCompensation](Modules/Bus/BusCompensation.md) the unit is per unit of the nominal bus voltage, and the duties are scaled to the
measured bus. Each modulator
converts this unit to the convention of its block. The sine PWM (`SinePwm`) takes the command as the phase amplitude of the bus, so
its modulation is linear up to a command of 1/2. A space-vector modulator, when a module adds one, converts the unit to the
convention of `SpaceVectorGenerator`, whose linear limit is 1/sqrt(3) of the bus. The duties are per unit in [0, 1] for every
modulator. A command past the linear limit is clamped by the loop to the duty range; the unclamped modulator output is outside
[0, 1] there.

## Non-finite inputs

For `float` and `double` (IQ has no NaN or infinity), a tick whose mechanical angle, phase current, command or current reference is NaN or
infinite outputs the zero vector: every duty is 0.5. The setters accept the value and stay chainable, and the next finite tick resumes.
A stopped loop also outputs 0.5. A tick that does not step the loop clears the limit readouts (`VoltageLimited()`, `MtpaLimited()`),
and the speed modules' previous angle: the first finite tick after it has no speed.

## Members

| Member | Present | Meaning |
|---|---|---|
| `SetMechanicalAngle(T turns)` | when an angle source is in the chain | the shaft angle read by the source, returns `Loop&` |
| `SetZeroOffset(T turns)` | when `Zero` is in the chain | the zero of the sensor at run time; the builder's `Zero` is the initial value. Returns `ResultStatus`: `ok`, or `invalidParameter` for a NaN, which keeps the previous zero |
| `SetCommand(T command)` | when `VoltageMode` is in the chain | the torque command, per unit of the bus voltage, returns `Loop&` |
| `SetCurrentReference(T id, T iq)` | when `CurrentLoop` is in the chain | the d and q current references, returns `Loop&` |
| `SetPhaseCurrents(T a, T b)` | when `CurrentSense` is in the chain | the raw phase currents of the tick, returns `Loop&` |
| `SetCurrentOffset(T a, T b)`, `SetCurrentGain(T a, T b)` | when `CurrentSense` is in the chain | the run-time calibration, returns `ResultStatus` |
| `SetBusVoltage(T volts)` | when `BusCompensation` is in the chain | the measured bus voltage, returns `ResultStatus` |
| `Resolve()` | always | one tick: the steps of the roles in the order of the tick order below, then the clamp of the duties to [0, 1]. Returns `Loop&` |
| `Get() const` | always | the duties of the last tick, as `LoopOut<T>` with `T duty[3]` |
| `Start()` | always | the loop runs on the next `Resolve` (the default); the first tick after it has no previous angle, so it has no speed |
| `Stop()` | always | the duties are held at 0.5 until `Start` |
| `Reset()` | always | each module's run-time values go to zero, and the tick signals to zero; the running state and the build-time zero are kept |

`Get()` returns a value, so the array of the result is copied: take `FOC::LoopOut<T> out = loop.Get();` and read `out.duty[k]`.

## Tick order

`Resolve()` runs the steps of the roles in this order. A role runs only the modules that are in the chain:

1. Currents: `CurrentSense` corrects the raw phase currents by their offsets and gains, and gives the stationary currents `alpha` and
   `beta`. It reads no angle.
2. Angle source: `AbsoluteSensor` gives `theta = wrap((mechanical - zero) * pole pairs)`. The wrap is `x - floor(x)` for float and
   the low bits of the raw value for IQ.
3. Angle join: no module has this role yet.
4. Sensing: `Alignment` holds the angle at 0.75 turn while its procedure runs, and sets the zero offset on its last tick.
5. Loops: `Position`, then `SpeedLoop` or `SpeedScale`, then `FieldWeakening` and `Mtpa` (see [LoopBuilder](LoopBuilder.md)).
6. Torque path: `VoltageMode` sets `vd = 0` and `vq = command`; `CurrentLoop` runs its controllers and sets `vd` and `vq`.
7. Modulator: `SinePwm` gives `alpha = vd cos theta - vq sin theta`, `beta = vd sin theta + vq cos theta`, the phases
   `a = alpha`, `b = -alpha/2 + sqrt3/2 beta`, `c = -alpha/2 - sqrt3/2 beta`, and the duties `0.5 + phase`. `SpaceVector` is the other modulator, in the same role.
8. Bus: `BusCompensation` scales the duties about 0.5 by nominal over measured bus voltage.
9. The duties are clamped to [0, 1].

The equations are the inverse Park and inverse Clarke transformations (Krause, Wasynczuk, Sudhoff and Pekarek, *Analysis of
Electric Machinery and Drive Systems*, 3rd ed.), and the linear sine PWM of Holtz, "Pulsewidth modulation for electronic power
conversion", Proc. IEEE 1994.

The setters of a module are present only when the module is in the chain: a loop without `AbsoluteSensor` has no
`SetMechanicalAngle`, and a call of it is a compile error (`has no member named 'SetMechanicalAngle'`).

## Modules

| Module | Role | Page |
|---|---|---|
| `AbsoluteSensor(polePairs)`, `Zero(turns)` | angle source | [AbsoluteSensor](Modules/Angle/AbsoluteSensor.md) |
| `Handover(HandoverConfig)` | angle join | [Handover](Modules/Angle/Handover.md) |
| `VoltageMode()` | torque path | [VoltageMode](Modules/Torque/VoltageMode.md) |
| `SinePwm()` | modulator | [SinePwm](Modules/Modulation/SinePwm.md) |
| `LibraryTrig()` | option, float only | [LibraryTrig](Modules/Option/LibraryTrig.md) |

The chain must hold one angle source (two with a [Handover](Modules/Angle/Handover.md): a start source and a run source), one torque
path and one modulator. A refused chain does not compile, and the message names the
module, for example `FOC: the loop needs one modulator`.
