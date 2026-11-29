# Decoupling

Cross-coupling compensation of the dq current loop, an option of [CurrentLoop](../Torque/CurrentLoop.md). Header:
`Common/Utilities/Math/FOC/Modules/Option/Decoupling.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using IdPid = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.05236f).Integral(52.36f).OutputLimits(-1.0f, 1.0f).IntegratorLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<float>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<IdPid, IdPid>().SinePwm()
		.Decoupling(1e-3, 1e-3, 0.01, 16384.0, 24.0);
}>;

Drive drive;

void Step(float phaseA, float phaseB) {
	drive.SetPhaseCurrents(phaseA, phaseB).Resolve();
}
```

## Method

- `Decoupling(double ld, double lq, double psi, double sampleHz, double busVolts)`: the inductances in henries, the flux linkage in
  weber, the loop's sample rate in hertz and the bus voltage in volts. The option is given with `CurrentLoop`
  (`FOC: Decoupling needs CurrentLoop`), and once (`FOC: Decoupling is given twice`). The inductances must be positive.

## Equations

The electrical speed is `w = 2 pi fs dTheta` for the electrical angle difference `dTheta` of the tick (turns, wrapped to
[-1/2, 1/2)). The decoupled voltages, per unit of the bus, are

    vd = PI(id* - id) - w Lq iq / Vbus
    vq = PI(iq* - iq) + w (Ld id + psi) / Vbus

which are the terms of the dq model of a permanent-magnet machine (Krause, Wasynczuk, Sudhoff and Pekarek, *Analysis of Electric
Machinery and Drive Systems*, 3rd ed.). The loop computes the coefficients once: `2 pi fs Lq / Vbus`, `2 pi fs Ld / Vbus` and
`2 pi fs psi / Vbus`, and each tick multiplies them by `dTheta`.

With the decoupling, the PI controllers see the same errors as without it, so the two loops differ only by these terms at each tick.
