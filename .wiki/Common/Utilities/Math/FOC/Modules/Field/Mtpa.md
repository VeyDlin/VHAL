# Mtpa

Maximum torque per ampere of an interior permanent-magnet machine: the d-axis current reference that gives the least current for the
torque set by the q-axis reference. It is applied on each tick before the current PI of [CurrentLoop](../Torque/CurrentLoop.md). Header:
`Common/Utilities/Math/FOC/Modules/Field/Mtpa.h`. It needs CurrentLoop and no other option.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using IdPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// Ld = 20 mH, Lq = 30 mH, psi = 0.1 Wb: c = psi / (2 (Lq - Ld)) = 5 A.
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<IdPid, IdPid>()
		.Mtpa(0.1, 0.02, 0.03).SinePwm();
}>;

Drive drive;

void Step(IQ<24, 64> iqReference, IQ<24, 64> phaseA, IQ<24, 64> phaseB) {
	drive.SetCurrentReference(IQ<24, 64>(0), iqReference).SetPhaseCurrents(phaseA, phaseB).Resolve();
}
```

## Method

- `Mtpa(double psi, double ld, double lq)`: the flux linkage in weber and the inductances in henries. The inductances must be positive
  (`FOC: Mtpa needs positive inductances`), and Ld must differ from Lq (`FOC: Mtpa needs Ld and Lq to differ`). The option is given once
  (`FOC: Mtpa is given twice`) and needs CurrentLoop (`FOC: Mtpa needs CurrentLoop`). It is not given with
  [Alignment](../Angle/Alignment.md) in the current mode (`FOC: Mtpa is not given with Alignment`), because the procedure holds the d
  reference while it runs.
- The d reference that [CurrentLoop](../Torque/CurrentLoop.md) reads is replaced by the MTPA value on each tick. The `id` of
  `SetCurrentReference` is therefore not used when Mtpa is given; the `iq` is used as the q reference, and a speed loop writes it as
  before.
- The constant `c = psi / (2 (Lq - Ld))` is computed once, in double, at build time and rounded once to the number type. A value
  beyond the range of the number type is refused (`FOC: Mtpa's current constant is beyond the range of the number type`).

## Equations

The stationary torque of the dq model of a permanent-magnet machine (Krause, Wasynczuk, Sudhoff and Pekarek, *Analysis of Electric
Machinery and Drive Systems*) is `T = 1.5 p (psi iq + (Ld - Lq) id iq)`. A constant-torque curve is tangent to the current circle
`id^2 + iq^2 = const` where, with `k = Lq - Ld`,

    k id^2 - psi id - k iq^2 = 0.

The root of the MTPA point is

    id = (psi - sqrt(psi^2 + 4 k^2 iq^2)) / (2 k) = c - sgn(k) sqrt(c^2 + iq^2),    c = psi / (2 k).

For `Lq > Ld` the reference is `c - sqrt(c^2 + iq^2)`, which is 0 at `iq = 0`. For `Lq < Ld` it is `c + sqrt(c^2 + iq^2)`, which is also 0 at
`iq = 0` because `c` is then negative. The test `TestLoopField.cpp` scans the torque over 10000 angles of the current circle for both
signs and compares the value with the root.

The derivation above is the check of this page. The published forms of the same locus were not consulted for it.

## Range

For an IQ loop, `c^2 + iq^2` and `2 |c| + |iq|` must fit the number type. The builder refuses `|2c|` beyond the range. At run time,
a tick whose `c^2 + iq^2` or `2 |c| + |iq|` is beyond the range outputs the zero vector (every duty 0.5), as a NaN does. The radicand is
formed in the wide form (`WideMultiply`), so the square of `c` is not rounded before the sum. A float loop has no such refusal: a NaN or
an infinite radicand is the case that gives the zero vector.

## The motor constants

`Mtpa` keeps its own copy of `psi`, `Ld` and `Lq`. A loop with the [Decoupling](../Option/Decoupling.md) option also holds the same
motor's coefficients. The two must describe the same motor: the loop does not compare them.
