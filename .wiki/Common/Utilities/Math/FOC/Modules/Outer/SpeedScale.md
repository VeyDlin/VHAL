# SpeedScale

The speed loop of the voltage torque path: a speed PI whose output is the q-axis voltage command of [VoltageMode](../Torque/VoltageMode.md),
per unit of the bus. It is a servo loop without a current loop: the speed error sets the voltage, and the sine PWM turns it into
duties. The speed is measured as in [SpeedLoop](SpeedLoop.md).
Header: `Common/Utilities/Math/FOC/Modules/Outer/SpeedLoop.h` and `SpeedScale.h`. It needs [VoltageMode](../Torque/VoltageMode.md).

```cpp
#include <Utilities/Math/FOC/Loop.h>
#include <Utilities/Result/ResultStatus.h>

// The rate of the controller is the loop's tick rate divided by the period (4 ticks): 16384 / 4.
using SpeedPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.1f).Integral(2.0f).OutputLimits(-0.5f, 0.5f).IntegratorLimits(-0.5f, 0.5f).FixedRate(4096);
}>;

using Servo = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).VoltageMode().SinePwm().template SpeedScale<SpeedPid>(4);
}>;

Servo servo;

void Step(float turnsPerSecond, float mechanical) {
	servo.SetMechanicalAngle(mechanical).Resolve();
	if (servo.SetSpeedReference(turnsPerSecond) != ResultStatus::ok) {
		return; // refused: the previous reference stays
	}
}
```

## Methods

- `SpeedScale<SpeedController>(uint32 ratio)`: adds the voltage speed loop with its controller, given as a type, as
  [SpeedLoop](SpeedLoop.md) does. It needs `VoltageMode`, and a loop has one speed module. A controller with `CyclicInput` is refused,
  and the `FixedRate` must be the loop rate divided by `ratio`, a rule that the library cannot check (see SpeedLoop).

## Setters and queries

- `SetSpeedReference(F turnsPerSecond)`, `GetSpeed()`: as for [SpeedLoop](SpeedLoop.md), with the same results.

## Behaviour

At the end of each period the controller runs on the measured speed, and its output replaces the command of VoltageMode: the q voltage
is the controller's output, and the d voltage is zero. The command set with `SetCommand` is not used while the loop has SpeedScale.

## Equation

With `r = w_ref / f` and the period speed `s`, the voltage command is `vq = PI(r - s)` in per unit of the bus. The duties are those of
the sine PWM of [SinePwm](../Modulation/SinePwm.md) for the vector `(vd, vq) = (0, vq)` at the electrical angle. At electrical angle zero
they are `0.5`, `0.5 + (sqrt3/2) vq` and `0.5 - (sqrt3/2) vq`.
