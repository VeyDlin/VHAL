# VoltageMode

The voltage torque path: the d-axis voltage is zero and the q-axis voltage is the command. Header:
`Common/Utilities/Math/FOC/Modules/Torque/VoltageMode.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm();
}>;

Drive drive;

void Step() {
	drive.SetMechanicalAngle(0.0f).SetCommand(0.25f).Resolve();
}
```

## Method

- `VoltageMode()`: adds the path. It takes no arguments, and it may be given once.

## Setter

- `SetCommand(T command)` on the loop: the q-axis voltage, per unit of the bus. The phase amplitude of the sine PWM is the command,
  so the linear limit is 1/2 (the duties stay in [0, 1] up to that amplitude, and the loop clamps them beyond it).

## Equations

`vd = 0`, `vq = command`. The inverse Park transformation of these gives the stationary voltages in
[SinePwm](../Modulation/SinePwm.md).
