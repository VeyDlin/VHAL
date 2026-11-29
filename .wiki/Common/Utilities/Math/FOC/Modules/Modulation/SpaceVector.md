# SpaceVector

The space vector modulator in its common-mode form. Header:
`Common/Utilities/Math/FOC/Modules/Modulation/SpaceVector.h`, which uses `SpaceVectorGenerator.h` and the inverse Park transformation of `ParkRotation.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SpaceVector();
}>;

Drive drive;

void Step() {
	drive.SetMechanicalAngle(0.0f).SetCommand(0.5f).Resolve();
}
```

## Method

- `SpaceVector()`: adds the modulator. It takes no arguments, and it may be given once. It replaces [SinePwm](SinePwm.md): a loop
  with both is refused (`FOC: one modulator`).

## Equations

The stationary voltages of the voltage vector (`vd`, `vq`) at the electrical angle `theta` are
`alpha = vd cos theta - vq sin theta` and `beta = vd sin theta + vq cos theta`. The phases are
`a = alpha`, `b = -alpha/2 + (sqrt3/2) beta`, `c = -alpha/2 - (sqrt3/2) beta`. The common mode is the mean of the largest and the
smallest phase, and each duty is `0.5 + (phase - common mode)`.

## Linear range

The command is per unit of the bus, as for [SinePwm](SinePwm.md). The modulation is linear for an amplitude up to `1/sqrt3`
(about 0.577): the peak phase, 0.866 of the amplitude, then reaches a duty of 1. Beyond it the loop clamps the duties to `[0, 1]`,
so the output of a command of 0.8 is clamped at the peaks.

The same command has a larger linear range than the sine PWM (0.5), which is the reason to choose this modulator. Holtz,
"Pulsewidth modulation for electronic power conversion", Proc. IEEE 1994.
