# BusCompensation

Bus voltage compensation: the duties are scaled about 0.5 by the nominal bus voltage over the measured one, so a phase voltage
keeps its value when the bus sags or rises. Header: `Common/Utilities/Math/FOC/Modules/Bus/BusCompensation.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().BusCompensation(24.0f);
}>;

Drive drive;

void Step(float measuredVolts) {
	drive.SetBusVoltage(measuredVolts);
	drive.SetMechanicalAngle(0.0f).SetCommand(0.25f).Resolve();
}
```

## Method

- `BusCompensation(F nominalVolts)`: adds the module with the nominal bus voltage, in volts. The value must be positive
  (`FOC: the bus voltage must be positive`) and within the range of the number type. It may be given once.

## Setter

- `SetBusVoltage(T volts)` on the loop, returns `ResultStatus`:
  - `ok`: the measured voltage is set, and the scale is `nominal / volts`.
  - `invalidParameter`: the value is not positive or not finite. The previous scale is kept.
  - `outOfRange`: the ratio `nominal / volts` does not fit the number type (a float ratio is infinite, or an IQ ratio saturates).
    The previous scale is kept.

## The command unit

The command of the loop is per unit of the nominal bus voltage. With this module the phase voltage of a command `u` is
`u` times the nominal bus over the measured bus, so the loop's duties are `0.5 + u s` with `s = nominal / measured`, after the
modulator and before the clamp. Without the module, the command is per unit of the bus that the modulator sees.

## Reset

`Reset` sets the scale back to 1, which is the scale of a measured voltage equal to the nominal one. The nominal voltage is kept.

## Equations

With the sine PWM, the duty of phase `x` is `0.5 + v_x`. The compensated duty is `0.5 + v_x nominal / measured`, which is the
phase voltage of the nominal bus. The scale is computed once when the measurement is set, so a tick multiplies each centred duty
once.
