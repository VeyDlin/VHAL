# Handover

The handover joins two angle sources, so that a drive starts from rest on an open-loop angle and runs on the angle of a run source.
The start source is `OpenLoop`: its frequency ramps up while the rotor follows it. The run source is `AbsoluteSensor`, `ResolverAngle` or
`SensorlessSmo`: its angle is trusted once the two agree in speed (and, for `SensorlessSmo`, once its observer has converged). The join
then blends the run source's angle into the loop's angle over a number of ticks, so the loop's angle moves continuously. The module is
in the role `angleJoin`, after the angle sources and before the sensing, and it is given with `Handover(HandoverConfig)`. Header:
`Common/Utilities/Math/FOC/Modules/Angle/Handover.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Current = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).FixedRate(20000);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>()
		.OpenLoop(20000)
		.AbsoluteSensor(4)
		.Handover(FOC::HandoverConfig{
			.startCurrent = 0.2,
			.acceleration = 400.0,
			.handoverSpeed = 20.0,
			.speedTolerance = 4.0,
			.measureRatio = 20,
			.agreeTicks = 5,
			.joinTicks = 200,
			.timeoutTicks = 3000
		})
		.CurrentSense()
		.template CurrentLoop<Current, Current>()
		.SpaceVector();
}>;

Drive drive;

void Start() {
	drive.StartHandover(30.0f);
}

bool Running() {
	return drive.HandoverState() == FOC::HandoverPhase::running;
}

void Tick() {
	drive.SetMechanicalAngle(0.25f).SetPhaseCurrents(0.1f, -0.05f).Resolve();
}
```

A loop has one start source and one run source with a handover, and no other angle source: `OpenLoop` with one of the three run sources.
Without a handover a loop has one angle source, as before.

The start is from rest: the procedure begins with the rotor at rest, and it is accepted only from the idle or failed phase. A start on a
rotor that still turns, or a second start while the procedure runs, is not built: `StartHandover` is refused with `busy`.

## Procedure

`HandoverState()` reads the phase, `HandoverPhase`, which has five values:

- `idle`: the phase after the build, `Reset` and `Start`. The current references are held at zero, so the loop makes no torque, and the
  joined angle is the start source's. `StartHandover` is accepted here.
- `starting`: the current references are held. The id reference is zero and the iq reference is the start current, with the sign of
  the direction. The user's references are kept and restored at the join. The open loop's frequency ramps at the acceleration, up to
  the handover speed. Each tick the speed of each source is measured over a window of `measureRatio` ticks, and the rule below is
  tested. The joined angle is the start source's angle.
- `joining`: the join runs for `joinTicks` ticks (see Join).
- `running`: the joined angle is the run source's angle.
- `failed`: the rule did not hold within `timeoutTicks` of `StartHandover`. The loop stops (the duties are 0.5), the user's references
  are restored, and the phase reads `failed`. `StartHandover` is accepted again from here.

`StartHandover(turnsPerSecond)` starts the procedure from its first tick, from the idle or failed phase. It takes the direction from the
sign of its argument. Its magnitude is not used: the frequency ramps to the configured handover speed. Its refusals: `busy` in the
starting, joining and running phases; `invalidParameter` for a zero or NaN argument; `outOfRange` for a magnitude of half a turn per tick
or more (at the sample rate); `notReady` while the loop is stopped, since a request made then would be idled by the next `Start`. `Start`
comes first: after a failure, call `Start`, then `StartHandover`. A refused call leaves the procedure as it was.

## Configuration

`HandoverConfig` (SI units, electrical turns and seconds; the builder checks each value, and the loop's rules check the values that
depend on the sample rate):

| Field | Unit | Range | Meaning |
|---|---|---|---|
| `startCurrent` | per unit of the loop's current | (0, 1] | the iq reference the start holds, with the sign of the direction |
| `acceleration` | electrical turns per second squared | positive | the ramp of the open loop's frequency |
| `handoverSpeed` | electrical turns per second | positive, below half a turn per tick of the open loop | the start speed at which the join may begin, and the frequency the ramp reaches |
| `speedTolerance` | electrical turns per second | positive | how far the run source's speed may differ from the start source's |
| `measureRatio` | ticks | at least 1 | the length of a speed window |
| `agreeTicks` | ticks | at least 1 | the consecutive ticks the rule must hold |
| `joinTicks` | ticks | at least 1 | the length of the join |
| `timeoutTicks` | ticks | at least `agreeTicks` | the ticks the rule may take from `StartHandover` |

The handover speed, the tolerance and the acceleration are stored in the setup number type: `float` for an `IQ`, and the number type
itself for a `float` or a `double`. The speed window (`measureRatio` ticks) must fit the number type's range.

## The rule

At the end of each speed window the start speed and the run speed are taken from that window. The rule holds on a tick when:

- the start speed, in the direction, is at least the handover speed less the start margin and the threshold's rounding (see Limits);
- the run speed differs from the start speed by at most the tolerance;
- the run source is ready: `SensorlessSmo` has converged (its observer's `IsConverged`, which can change at every tick); the other run
  sources are always ready.

The rule holds for `agreeTicks` consecutive ticks, then the join starts. The two speeds change only at the window ends, so the first two
conditions change only there. The readiness can change at any tick. The angles of the two sources are not required to agree: an
open-loop start lags the rotor by the load angle.

## Join

At the first joining tick the offset is the start angle minus the run angle, wrapped to half a turn. The joined angle is the run
angle plus the offset times the remaining fraction of `joinTicks`: it is the start angle at the first joining tick, and it falls
linearly to the run angle at the end of the join. The user's id reference is restored at the first joining tick.

The speed loop is held until the join. With a `SpeedLoop`, the iq reference stays at the start current, and the speed PI's tracking
holds its output at that value. At the first speed period end after the join starts, the PI runs once with tracking on, so its output
is the held iq. The tracking is then released and the speed loop takes the iq. Without a `SpeedLoop` the user's iq reference is
restored at the join.

## Measured angle

The speed loop, the speed of `SpeedScale`, the decoupling of `CurrentLoop` and the speed of `FieldWeakening` difference consecutive
angles. With a handover they difference `MeasuredAngle`: before the join, the loop's angle; from the first joining tick on, the run
angle plus the offset of that tick. The offset is then held until `Reset` or `Restart`, so the join's offset ramp enters no difference.
The measured angle at the first joining tick equals the start angle, so every difference is continuous across the switch.

## Holds and references

While the procedure holds the references (in the idle phase too, at zero), the user's `SetCurrentReference` values are saved and written
to the loop when the hold ends. The saved values are the last values the user set, so a failure uses them. `Reset` clears them.

## Failure, restart and stop

When the rule has not held `timeoutTicks` ticks after `StartHandover`, the procedure fails: the loop stops, the references are restored,
and `HandoverState()` reads `failed`.

`Stop` holds the duties at 0.5. `Start` after a stop goes to the idle phase: the references are held at zero and the start source's
frequency is zero, so the procedure must be started again from rest. `Reset` also goes to idle, and clears the saved references.

A tick that does not step the loop (a stopped loop, or a non-finite angle) clears the rule's count and both speed windows, so after the
gap the windows are primed again and no speed from before the gap completes the rule.

## The closed-loop start

`TestClosedSensorlessStart.cpp` runs the start on the plant of the closed-loop harness (the sourced maxon EC 45 flat 251601 set, 24 V, with the
stator voltage held in the stator frame over each tick): an `OpenLoop` start source, a `SensorlessSmo` run source, `CurrentSense` with a
calibrated sensor (an offset and a gain error on the plant's phase sensor), `CurrentLoop`, and a `SpeedLoop`, without decoupling. The
start runs from rest with a load torque of 5 mN m: the start current holds 0.5 A, the open-loop frequency ramps at 200 turns per second
squared to 40 turns per second, and the join runs 400 ticks. The speed loop then holds 60 rad/s mechanical, and a load step of 15 mN m runs
from 0.4 s to 0.6 s.

The checks, in float, double and IQ<24, 64>:

- the phases are starting, joining and running, each entered once, and the join is within the timeout;
- while starting, the id reference is zero and the iq reference is the start current, within one rounding;
- the open-loop frequency follows the ramp, and the join's joined angle is the start angle at the join and its step is the run step less the
  offset over the join ticks;
- the observer's angle after the join satisfies a per-tick invariant evaluated on the plant's speed trajectory, every tick (the formula and
  its constants are in [SensorlessSmo](SensorlessSmo.md#the-closed-loop-start); it is not a derived bound on the closed loop);
- in the steady windows before the load step and after its return, the speed is within the model's settled error and the angle within the
  same per-tick invariant;
- the limits do not act from the join on, and the speed reaches 2 percent of the reference within 0.2 s of the join;
- a start with a current too low to drag the rotor fails at its timeout, never joins, and leaves the loop stopped.

The load step's transient is printed against the model's load response, with no bound.

## Limits

- `Alignment` is refused with `Handover`: both hold the references and set the angle at start, so a loop takes one of them.
- `Position`, `ZeroOffset` and `Alignment` keep their rules: `Position` reads the absolute sensor's mechanical angle, and
  `ZeroOffset` needs an absolute sensor or a resolver (so it is refused with a `SensorlessSmo` run source).
- The handover needs `CurrentLoop`, since the start holds the current references. A speed loop needs a positional speed PI with
  `Integral` and `Tracking`: a velocity-form PI has no tracking, so it is refused.
- The start margin: the start speed is a sum of the open loop's angle steps. Each step is the increment rounded to 2^-32 turn per tick,
  and the sum telescopes to the difference of two angles, each rounded to the grid of the number type. A ramp at the handover speed
  therefore reads up to the margin below it. The threshold is stored below the margin by its own rounding (half a grid step of the
  number type, and two half ulps of the float setup at 0.02, 2^-29), so the stored threshold is never above the margin. The threshold
  is therefore the handover speed less `2q + measureRatio 2^-33` turns per window, less the rounding, with `q` the grid of the angle:
  2^-Q for an IQ, 2^-24 for a float, zero for a double.
- An IQ holds no NaN: the conversion of NaN to an IQ is the raw value zero, which the zero refusal takes. A float NaN is refused with
  `invalidParameter`.
- The outOfRange refusal of `StartHandover` needs a magnitude of half a turn per tick, that is, half the sample rate. An `IQ<Q>`
  takes at most 2^(31-Q) turns per second, so with an `IQ<24>` the refusal is reachable only at a sample rate of 256 Hz or less.
- The rule against a `SensorlessSmo` run source driven by the plant is checked by the closed-loop start (below). The loop there has no
  decoupling; see [SensorlessSmo](SensorlessSmo.md#the-closed-loop-start) for why.
- Two start sources cannot be built: `OpenLoop` given twice is refused ("FOC: OpenLoop is given twice"), so the chain has one start
  source. The compile-fail snippets are the one source, the two run sources, the voltage path, the velocity-form speed PI, the speed PI
  without tracking, and the alignment.
