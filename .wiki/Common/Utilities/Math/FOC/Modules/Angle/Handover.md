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
	drive.SetCurrentReference(0.0f, 0.0f);
	drive.StartHandover(30.0f);
}

void Tick() {
	drive.SetMechanicalAngle(0.25f).SetPhaseCurrents(0.1f, -0.05f).Resolve();
}
```

A loop has one start source and one run source with a handover, and no other angle source: `OpenLoop` with one of the three run sources.
Without a handover a loop has one angle source, as before.

## Procedure

`StartHandover(turnsPerSecond)` starts the procedure from its first tick. The procedure has four phases, read by `HandoverState()`:

- `starting`: the current references are held. The id reference is zero and the iq reference is the start current, with the sign of
  the direction. The user's references are kept and restored at the join. The open loop's frequency ramps at the acceleration, up to
  the handover speed. Each tick the speed of each source is measured over a window of `measureRatio` ticks, and the rule below is
  tested. The joined angle is the start source's angle. Before `StartHandover` is called the handover is `starting` too, with no
  holds, and the loop runs on the open loop's angle at its current frequency.
- `joining`: the join runs for `joinTicks` ticks (see Join).
- `running`: the joined angle is the run source's angle.
- `failed`: the rule did not hold within `timeoutTicks` of `StartHandover`. The loop stops (the duties are 0.5), the user's references
  are restored, and the phase reads `failed` until `Start` runs the procedure again.

`StartHandover` takes the direction from the sign of its argument. Its magnitude is not used: the frequency ramps to the configured
handover speed. A zero or NaN argument is refused with `invalidParameter`, and a magnitude of half a turn per tick or more (at the
sample rate) with `outOfRange`. A refused call leaves the procedure as it was.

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

The handover speed, the tolerance and the acceleration are stored in the setup number type; the speed window (`measureRatio` ticks)
must fit the number type's range.

## The rule

At the end of each speed window the rule is evaluated for the tick. It holds when:

- the start speed, in the direction, is at least the handover speed less the start margin (see Limits);
- the run speed differs from the start speed by at most the tolerance;
- the run source is ready: `SensorlessSmo` has converged (its observer's `IsConverged`); the other run sources are always ready.

The rule holds for `agreeTicks` consecutive ticks, then the join starts. The rule's conditions are checked on the speeds of the last
complete window, so they change only at the window ends. The angles of the two sources are not required to agree: an open-loop start
lags the rotor by the load angle.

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

While the procedure holds the references, the user's `SetCurrentReference` values are saved and written to the loop when the hold
ends. The saved values are the last values the user set, so a failure or a restart uses them.

## Failure and restart

When the rule has not held `timeoutTicks` ticks after `StartHandover`, the procedure fails: the loop stops, the references are restored,
and `HandoverState()` reads `failed`. `Start` runs the procedure again from its starting phase, if `StartHandover` has been called since
the build or the last `Reset`. `Reset` puts the procedure back to not started, with the references and the speed windows at zero.
`Stop` holds the duties at 0.5, and a tick that does not step the loop clears the speed windows.

## Limits

- `Alignment` is refused with `Handover`: both hold the references and set the angle at start, so a loop takes one of them.
- `Position`, `ZeroOffset` and `Alignment` keep their rules: `Position` reads the absolute sensor's mechanical angle, and
  `ZeroOffset` needs an absolute sensor or a resolver (so it is refused with a `SensorlessSmo` run source).
- The handover needs `CurrentLoop`, since the start holds the current references. A speed loop needs a positional speed PI with
  `Integral` and `Tracking`: a velocity-form PI has no tracking, so it is refused.
- The start margin: the start speed is a sum of the open loop's angle steps. Each step is the increment rounded to 2^-32 turn per tick,
  and the sum telescopes to the difference of two angles, each rounded to the grid of the number type. A ramp at the handover speed
  therefore reads up to the margin below it, so the threshold is the handover speed less `2q + measureRatio 2^-33` turns per window,
  with `q` the grid of the angle: 2^-Q for an IQ, 2^-24 for a float, zero for a double.
- The outOfRange refusal of `StartHandover` needs a magnitude of half a turn per tick, that is, half the sample rate. An `IQ<Q>`
  takes at most 2^(31-Q) turns per second, so with an `IQ<24>` the refusal is reachable only at a sample rate of 256 Hz or less.
- Two start sources cannot be built: `OpenLoop` is given once.
- The readiness of `SensorlessSmo` is the observer's `IsConverged`, which is a readout of the observer, so the observer's accuracy
  decides when the join can start.
