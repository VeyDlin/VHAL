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

With the [Decoupling](../Option/Decoupling.md) option, the constants come from its coefficients, and `Mtpa()` takes no arguments:

```cpp
#include <Utilities/Math/FOC/Loop.h>

using IdPid = PID::Controller<+[] {
	return PID::Builder<IQ<24, 64>>().Proportional(0.05f).Integral(52.0f).OutputLimits(-1.0f, 1.0f).FixedRate(16384);
}>;

// fs = 5 kHz, Ld = 20 mH, Lq = 30 mH, psi = 20 mWb, Vbus = 24 V: c = 1 A.
using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).CurrentSense().template CurrentLoop<IdPid, IdPid>()
		.Decoupling(0.02, 0.03, 0.02, 5000.0, 24.0).Mtpa().SinePwm();
}>;

Drive drive;

void Step(IQ<24, 64> iqReference, IQ<24, 64> phaseA, IQ<24, 64> phaseB) {
	drive.SetCurrentReference(IQ<24, 64>(0), iqReference).SetPhaseCurrents(phaseA, phaseB).Resolve();
}
```

## Method

- `Mtpa(double psi, double ld, double lq)`: the flux linkage in weber and the inductances in henries. The constant
  `c = psi / (2 (Lq - Ld))` is computed in double at build time and rounded once to the number type. The inductances must be positive
  (`FOC: Mtpa needs positive inductances`), and Ld must differ from Lq (`FOC: Mtpa needs Ld and Lq to differ`). The option is given once
  (`FOC: Mtpa is given twice`) and needs CurrentLoop (`FOC: Mtpa needs CurrentLoop`). It is not given with
  [Alignment](../Angle/Alignment.md) in the current mode (`FOC: Mtpa is not given with Alignment`), because the procedure holds the d
  reference while it runs. It is not given with Decoupling (`FOC: Mtpa takes its constants from Decoupling`).
- `Mtpa()`: the constants come from the [Decoupling](../Option/Decoupling.md) option of the loop, which is then required
  (`FOC: Mtpa with no arguments needs Decoupling`). Its coefficients share the scale `2 pi fs / Vbus`, so the constant is
  `c = crossPsi / (2 (crossD - crossQd)) = psi / (2 (Lq - Ld))`. The Decoupling builder computes it in double at build time and rounds it
  once, so the loop's start-up only copies it. The inductances must differ (`FOC: Mtpa needs Ld and Lq to differ`).
- A constant whose `2 |c|` is beyond the range of the number type is refused (`FOC: Mtpa's current constant is beyond the range of the
  number type`).
- The d reference that [CurrentLoop](../Torque/CurrentLoop.md) reads is replaced by the MTPA value on each tick. The `id` of
  `SetCurrentReference` is therefore not used when Mtpa is given; the `iq` is used as the q reference, and a speed loop writes it as
  before. When [FieldWeakening](FieldWeakening.md) is given, the q reference of the tick is first limited to its q bound, and the MTPA
  value is taken from that limited q reference. The d bound of FieldWeakening then applies to the MTPA value.
- `MtpaLimited() const`: true when the last tick held the d reference at the range limit of the number type (see Range). A stopped or
  non-finite tick reads false.

## Equations

The stationary torque of the dq model of a permanent-magnet machine (Krause, Wasynczuk, Sudhoff and Pekarek, *Analysis of Electric
Machinery and Drive Systems*) is `T = 1.5 p (psi iq + (Ld - Lq) id iq)`. A constant-torque curve is tangent to the current circle
`id^2 + iq^2 = const` where, with `k = Lq - Ld`,

    k id^2 - psi id - k iq^2 = 0.

The root of the MTPA point is

    id = (psi - sqrt(psi^2 + 4 k^2 iq^2)) / (2 k) = c - sgn(k) sqrt(c^2 + iq^2),    c = psi / (2 k).

For `Lq > Ld` the reference is `c - sqrt(c^2 + iq^2)`. For `Lq < Ld` it is `c + sqrt(c^2 + iq^2)`. At `iq = 0` the reference is 0 when
`psi > 0` (then `c` has the sign of `k`), and `2c` when `psi < 0`.

The same locus is given in the published form of Morimoto et al. (IEEE Industry Applications Society annual meeting, 1994). The test
`TestLoopField.cpp` scans the torque over 10000 angles of the current circle for both signs, and checks the values at closed forms.

## Range

For an IQ loop, the radicand `c^2 + iq^2` is formed exactly in integers at the scale `2Q`: each square of a raw value below `2^31` is at
most `2^62`, so the sum fits in 64 bits. Its root is the digit-by-digit integer root of `IQSqrt.h`, and the reference is `c - sgn(k) root`.
When the reference leaves the range of the number type, it is held at the limit of the range (the most negative or the most positive raw
value), and `MtpaLimited()` reads true for that tick. A float reference is held at the largest float when it is infinite, the same way.

## The motor constants

With Mtpa given its constants in the call, the loop keeps its own copy of `c` and the sign. With the [Decoupling](../Option/Decoupling.md)
option, `Mtpa()` takes `c` from the Decoupling coefficients, so the loop holds one set of motor constants.
