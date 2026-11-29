# CurrentSense

Phase current sensing with two shunts. Header: `Common/Utilities/Math/FOC/Modules/Sensing/CurrentSense.h`, which uses
`ClarkeTransformation.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().CurrentSense();
}>;

Drive drive;

void Step(float phaseA, float phaseB) {
	drive.SetPhaseCurrents(phaseA, phaseB).Resolve();
}
```

## Method

- `CurrentSense()`: adds the sensing. It takes no arguments and may be given once. The offsets are 0 and the gains are 1 until
  they are set.

## Setters

- `SetPhaseCurrents(T a, T b)` on the loop: the raw currents of the tick, returns the loop. A value that is NaN or infinite gives the
  zero vector for that tick (float and double).
- `SetCurrentOffset(T a, T b)` on the loop, returns `ResultStatus`: `invalidParameter` for a value that is not finite; the previous
  offset is then kept.
- `SetCurrentGain(T a, T b)` on the loop, returns `ResultStatus`: the same rule.

## Equations

Each corrected phase current is `(raw - offset) gain`, and the phase c is `-a - b`. The amplitude-invariant Clarke transformation
of the two phases is `alpha = a` and `beta = (a + 2b) / sqrt3`. The stationary currents are kept in the module's data for a current
loop; the loop's signals are not changed.

Reference: Krause, Wasynczuk, Sudhoff and Pekarek, *Analysis of Electric Machinery and Drive Systems*, 3rd ed., the amplitude-invariant
transformation.

## Reset

`Reset` zeroes the raw currents and the stationary currents. The offsets and the gains are calibration and are kept.
