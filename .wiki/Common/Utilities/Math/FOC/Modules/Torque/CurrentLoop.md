# CurrentLoop

The current torque path: two PI controllers on the d and q currents, with the optional [Decoupling](../Option/Decoupling.md).
Header: `Common/Utilities/Math/FOC/Modules/Torque/CurrentLoop.h`. It needs [CurrentSense](../Sensing/CurrentSense.md).

```cpp
#include <Utilities/Math/FOC/Loop.h>

using IdPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.05236f).Integral(52.36f).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

using IqPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.05236f).Integral(52.36f).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<IdPid, IqPid>().SinePwm();
}>;

Drive drive;

void Step(float phaseA, float phaseB, float id, float iq) {
	drive.SetPhaseCurrents(phaseA, phaseB).SetCurrentReference(id, iq).Resolve();
}
```

## Method

- `CurrentLoop<IdController, IqController>()`: adds the torque path with the two controllers, given as types. Each is a
  `PID::Controller` of the loop's number type (`float`, `double` or `IQ`), built in its own builder lambda. The controllers' sampling
  rate is the rate of the loop. A loop has one torque path: `CurrentLoop` and `VoltageMode` are not both given. A second
  `CurrentLoop` call is refused (`FOC: CurrentLoop is given twice`), with the same or other controllers.

## Setter

- `SetCurrentReference(T id, T iq)` on the loop: the d and q current references, in the units of the current sense (amperes).
  Returns `Loop&`. A NaN or infinite reference gives the zero vector for the tick (float and double).

## Equations

The stationary currents `alpha` and `beta` come from [CurrentSense](../Sensing/CurrentSense.md). The Park transformation in turns
at the electrical angle `theta` gives `id = alpha cos theta + beta sin theta` and `iq = beta cos theta - alpha sin theta`.

The controllers give `vd = PI(id* - id)` and `vq = PI(iq* - iq)`. With [Decoupling](../Option/Decoupling.md) these are corrected by
the terms of the dq model. The voltages are then limited to the linear range of the modulator, a circle of radius 1/2 for
[SinePwm](../Modulation/SinePwm.md) and 1/sqrt3 for [SpaceVector](../Modulation/SpaceVector.md): the d axis is limited first, and the q
axis to the remaining radius `sqrt(r^2 - vd^2)`. The modulator then turns `(vd, vq)` into the duties at the same angle.

The inverse Park of `(vd, vq)` in the modulator is the transformation above, so a loop at its reference has `vd, vq` equal to
the controllers' outputs (no decoupling) and the plant's steady state is `vq = R iq* / Vbus` at zero speed.

Reference: Krause, Wasynczuk, Sudhoff and Pekarek, *Analysis of Electric Machinery and Drive Systems*, 3rd ed., the dq model.

## Units

The voltages are per unit of the bus. With [BusCompensation](../Bus/BusCompensation.md) the voltages are per unit of the nominal bus
(see that page). The controller gains are per unit of the bus per ampere: `Kp = L wc / Vbus`, `Ki = R wc / Vbus` for a first-order
current loop of bandwidth `wc`, and the PI zero at `R / L` cancels the plant pole.
