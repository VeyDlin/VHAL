# FirstOrderSection

A first-order section with input history: `y[n] = b0 x[n] + b1 x[n-1] - a1 y[n-1]`, with the coefficients of a Tustin design (see [Discretize](Discretize.md)). It is not `LowPass`, which is the backward-Euler one-pole and keeps no input history.

```cpp
#include <Utilities/Math/Filter/FirstOrderSection.h>
```

## Usage

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Filter/Discretize.h>
#include <Utilities/Math/Filter/FirstOrderSection.h>

float Filter(float input) {
	FirstOrderSection<float> section;
	section.Set(Discretize::TustinFirstOrder<float>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));
	return section.Process(input);
}

IQ<24> FilterIq(IQ<24> input) {
	FirstOrderSection<IQ<24>> fixedPoint;
	fixedPoint.Set(Discretize::TustinFirstOrder<IQ<24>>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));
	return fixedPoint.Process(input);
}
```

| Member | Description |
|---|---|
| `ResultStatus Set(const Discretize::FirstOrderCoefficients<T>&)` | Applies the coefficients; the state is kept. Returns `ResultStatus::outOfRange` and keeps the previous coefficients when one of `b0`, `b1`, `a1` does not fit: an IQ coefficient has a raw value within `CoefficientRawLimit` (51.2 for IQ<24>), a float coefficient is finite. |
| `T Process(T input)` | One sample. |
| `void Reset()` | Clears the history. A NaN in the state would otherwise stay there. |

```cpp
#include <Utilities/Math/Filter/Discretize.h>
#include <Utilities/Math/Filter/FirstOrderSection.h>

float Restart(FirstOrderSection<float>& section, float input) {
	section.Reset();
	return section.Process(input);
}
```

A floating-point section keeps one sum (the transposed direct form II). An IQ section keeps the input and output samples (the direct form I) and forms its three products in 64 bits: it rounds the sum once (ties toward +infinity) and carries the rounding remainder into the next sum, as the biquad does. The 64-bit sum does not overflow for coefficients of magnitude at most 4 when the type has at most 27 fraction bits (`FilterArithmetic::ProductSumFits`). The signal type must hold magnitudes up to 20.

## Accuracy

A step through the 10 Hz low-pass settles to 1 within 1e-5. The steady amplitude of a 10 Hz sine is 1/sqrt(2) within 1e-4. The IQ<24> section agrees with the double section of the same design to 2e-6 on a multitone of amplitude 0.75 over 2000 samples. The bound follows from the coefficient rounding: each coefficient is rounded by at most 2^-25, the DC gain of the section is 1 with a sensitivity of 1 / (1 + A1), about 16 for this design, so the three roundings move the steady output by at most 1.1e-6 for amplitude 0.75, and the carried remainder keeps the output rounding to one unit. The measured worst case is 1.3e-7.
