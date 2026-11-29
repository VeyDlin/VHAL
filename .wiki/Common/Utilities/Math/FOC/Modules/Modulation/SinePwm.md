# SinePwm

Centred sine PWM: the modulator that turns the voltage vector into the three duty cycles. Header:
`Common/Utilities/Math/FOC/Modules/Modulation/SinePwm.h`.

```cpp
#include <Utilities/Math/FOC/Loop.h>

using Drive = FOC::Loop<+[] {
	return FOC::LoopBuilder<IQ<24, 64>>().AbsoluteSensor(4).VoltageMode().SinePwm();
}>;
```

## Method

- `SinePwm()`: adds the modulator. It takes no arguments, and it may be given once. The loop needs one modulator.

## Equations

With the voltage vector `(vd, vq)` at the electrical angle `theta` (turns):

- `alpha = vd cos theta - vq sin theta`, `beta = vd sin theta + vq cos theta` (inverse Park, Krause et al.);
- phases `a = alpha`, `b = -alpha/2 + sqrt3/2 beta`, `c = -alpha/2 - sqrt3/2 beta` (inverse Clarke);
- duties `0.5 + phase`, linear for a phase amplitude up to 1/2 (Holtz, Proc. IEEE 1994).

The sine and cosine of an IQ angle are the binary-phase tables of `IQTrig.h` (`SinPhase<Q, L>`, `CosPhase<Q, L>`), reached by
shifting the raw turn value to the 32-bit phase. A float angle is the sine and cosine of `2 pi theta` in [Trig.h](../../../Trig.md),
or `std::sin` and `std::cos` with the [LibraryTrig](../Option/LibraryTrig.md) option.

## Accuracy

The duties agree with the same formula in double to 1.7e-7 for float (with Trig.h or with LibraryTrig) and to 1.1e-7 for `IQ<24, 64>`
at 200 seeded random angles (the test `TestLoopVoltage.cpp`).
