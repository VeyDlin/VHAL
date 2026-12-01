# ExtremumSeeker

Extremum seeking with a sinusoidal dither: the estimate of the maximum of an objective that can only be measured, one value per tick. It needs no model of the objective. The probe is the estimate plus a dither of amplitude `a` at frequency `f`, the objective is measured at the probe, and the estimate moves uphill.

```cpp
#include <Utilities/Math/Tuning/Extremum/Seeking.h>
```

## Method

Each tick the seeker applies the probe `theta + a sin(w t)`, and receives the objective `J` measured there. The measurement is washed by a first-order high-pass with corner `washout`, multiplied by the sine of the tick, and low-passed with corner `Demodulation`. The high-pass is `x - LowPassFilter(x)` with the same coefficients as `LowPassFilter`, but its state is primed at the first measurement instead of zero, so the object's level does not pass into the product at the start. `LowPassFilter` has no priming, so the washout is written out in the seeker. The product `z` is integrated:

```
theta += k h z,   h = 1 / FixedRate
```

The gain `k` is per second, like every rate-based parameter. The sine is the one of `DitherOscillator` (`Dither.md`). The ascent law is `theta += k h z`; a descent would be `theta -= k h z` and diverges from the peak (tested as a teeth check in `TestExtremumSeeker.cpp`).

## Requirement: time-scale separation

The averaging that makes the seeker work needs the loop slow against the dither. The builder refuses a configuration whose separation number

```
Q = k a Demodulation / (2 pi f^2)
```

is 0.04 or more, with the message `the separation number Gain Amplitude Demodulation / (2 pi Frequency^2) must be below 0.04`. The number `Q` is dimensionless: it is the ratio of the loop's natural frequency `w_n^2 = k a w_d / 2` to the dither frequency squared, up to a constant.

This is a requirement, not a derived bound. The measured edge of the averaging lies between `Q = 0.06` and `Q = 0.10` on the test's quadratic. The constant 0.04 keeps a margin below that edge. The owner's smallest configuration has `Q = 0.001`.

Q is the same number as the per-tick separation number, so a configuration is checked the same way whatever the tick rate.

## Stability of the sampled averaged system

Derived. Let `J` have curvature `J'' = -H < 0` near the peak, and let `G = (w tau)^2 / (1 + (w tau)^2)` be the washout factor, with `tau = 1 / (2 pi washout)` and `w = 2 pi f`. The demodulated gradient averages to `z = (a G / 2) J'(theta)`. With `p = T / (T + 1)`, `T = FixedRate / (2 pi Demodulation)` and `g = (k / FixedRate)(a G H / 2)(1 - p)`, the averaged error system is

```
x^2 - (1 + p - g) x + p = 0
```

Jury's conditions are `g > 0` and `g < 2 (1 + p)`, so the averaged system is stable when

```
0 < k a G H / (2 FixedRate) < 4 T + 2
```

The bound depends on the objective's curvature `H`, which the builder does not know. At the owner's gain (`k a = 0.05`), rate (1000 Hz) and corner (0.5 Hz), `T = 318.3` and `4 T + 2 = 1274.6`, so the bound needs `G H` below `2 * 1000 * 1274.6 / 0.05 = 5.1e7`. The separation rule binds first for the owner's configurations. The bound is checked by the convergence test, not by the builder.

## Time constant

For `w_d = 2 pi Demodulation` large against `k a G H / 2`, the slow root of the continuous averaged system is `-k a G H / 2`. The averaged time constant is therefore `1 / (k a G H / 2)` seconds. The owner's smallest configuration with `H = 2` has `k a G H / 2` of about `0.05` per second, so its time constant is about 20 seconds.

## Use

```cpp
#include <Utilities/Math/Tuning/Extremum/Seeking.h>

using Seeker = Tuning::ExtremumSeeker<+[] {
	return Tuning::ExtremumSeekerBuilder<float>()
		.Dither(0.1f, 2.0f)
		.Gain(0.5f)
		.HighPass(0.2f)
		.Demodulation(0.5f)
		.Initial(0.0f)
		.FixedRate(1000.0f);
}>;

// The value to apply this tick.
float Probe(Seeker& seeker) {
	return seeker.Input();
}

// The objective measured at the value of the last Probe.
ResultStatus Report(Seeker& seeker, float measured) {
	return seeker.Update(measured);
}
```

`Input()` returns the probe and holds it until it is reported, so a tick that is not reported is returned again without advancing the dither. `Update(measured)` returns `ResultStatus::invalidParameter` for a value that is not finite or for a report without a probe, and the estimate does not move. `Estimate()` is the searched value.

Turns on: a `Limits(min, max)` builder step clamps the estimate and the probe. Without it the estimate is not bounded.

## Accuracy

Requirement, not derived. After the run the estimate lies within the dither amplitude `a` of the peak. The averaging gives a neighbourhood of order `a`, with constants this track does not derive, so the tolerance is a requirement. The test runs ten averaged time constants (200 seconds at 1 kHz) and checks the requirement for the owner's configuration in float and in double.

## Size

The state is the oscillator, the demodulation filter, the washout (a `LowPassFilter`, with its state and the two coefficients it computes in its constructor) and the estimate, which the seeker object holds: 84 bytes of RAM in single precision. The probes keep the state across calls, so the compiler cannot fold the first tick. Measured at `-Os` (`SizeProfiles.cmake`):

| Probe | Text (bytes) | RAM (bytes) |
|---|---|---|
| `m4_seek_float`, Cortex-M4 with FPU | 432 | 84 |
| `m0_seek_float`, Cortex-M0+ soft float | 3488 | 84 |
