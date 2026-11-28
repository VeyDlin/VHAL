# Discretize

Helpers of the filter sections: the pre-warped tangent of a cut-off frequency and the first-order Tustin design.

```cpp
#include <Utilities/Math/Filter/Discretize.h>
```

## Prewarp

`Discretize::Prewarp(cutoffHz, sampleHz)` returns K = tan(pi cutoffHz / sampleHz). The bilinear transform with this K maps the analogue cut-off onto the requested digital one, so the cookbook formulas written with K are the bilinear designs with pre-warping at the cut-off. The design limit is 0 < cutoffHz < sampleHz / 4; it is not checked here.

```cpp
#include <Utilities/Math/Filter/Discretize.h>

float RuntimeK() {
	return Discretize::Prewarp(100.0f, 1000.0f);
}

constexpr double exactK = Discretize::Prewarp(100.0, 1000.0);
```

The float result is within 2e-6 relative of `std::tan`, and the measured error is 4e-7. The double result is within 1e-13 of `std::tan` (the constexpr tangent, `ConstexprMath::Tangent`), and it is evaluated at compile time when its argument is a constant.

## FirstOrderCoefficients

The coefficients of a first-order section, `y[n] = b0 x[n] + b1 x[n-1] - a1 y[n-1]`.

| Member | Description |
|---|---|
| `T b0`, `T b1`, `T a1` | The coefficients; the default is `b0 = 1`, the others 0. |

## TustinFirstOrder

`Discretize::TustinFirstOrder<T>(b0, b1, a0, a1, k)` designs H(s) = (b0 + b1 s) / (a0 + a1 s) with the bilinear transform and the pre-warp. The prototype is in units of the cut-off (its cut-off is at s = 1), and k is `Prewarp(cutoffHz, sampleHz)`. The arguments are in the setup type (`SetupReal<T>`).

```cpp
#include <Utilities/Math/Filter/Discretize.h>

Discretize::FirstOrderCoefficients<float> Lowpass10Hz() {
	return Discretize::TustinFirstOrder<float>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f));
}
```

The response of the section equals the analogue prototype at the pre-warped frequency, to double rounding. `TestDiscretize` checks it to 1e-12 in double against `(b0 + b1 s) / (a0 + a1 s)` at 0.1, 1 and 3 times the cut-off, for a unit low-pass and for a general prototype. A float design differs from the double design by less than 1e-5 in response at the cut-off.

`TustinSecondOrder` is not provided: the biquad designs are the cookbook forms, which use the tangent directly (see [Biquad](Biquad.md)).
