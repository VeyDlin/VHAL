# BiquadCascade

A chain of second-order sections (see [Biquad](Biquad.md)). `CascadeDesign` builds the sections of a constant chain, and `FixedBiquadCascade` computes them in the compiler. `BiquadCascade` takes its sections at run time.

```cpp
#include <Utilities/Math/Filter/BiquadCascade.h>
```

## CascadeDesign

`CascadeDesign<T, Coefficient = T, Count = 0>`: the section count grows in the type with each `Add`.

| Member | Description |
|---|---|
| `Add(BiquadDesign)` | Appends a section, computed in double. Returns the design with one more section. |
| `Coefficients()` | The sections, as an array. |
| `Trace()` | The fit of the chain: the first section whose coefficient does not fit, with its shape and value. |
| `sectionCount` | The number of sections. |

## FixedBiquadCascade

A chain whose sections fit is computed by the compiler; the object holds only the states. A section whose coefficient does not fit is a compile error that names its shape and value. A chain with no section does not compile (`at least one section`).

```cpp
#include <Utilities/Math/Filter/BiquadCascade.h>

using ButterworthFixed = FixedBiquadCascade<+[] {
	return CascadeDesign<float>()
		.Add(BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(0.5411961))
		.Add(BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(1.3065630));
}>;

float Filter(float input) {
	ButterworthFixed filter;
	return filter.Process(input);
}
```

| Member | Description |
|---|---|
| `SignalType Process(SignalType input)` | One sample through all sections in order. |
| `void Reset()` | Clears the history of every section. |

## BiquadCascade

`BiquadCascade<T, Sections, Coefficient = T>`.

| Member | Description |
|---|---|
| `ResultStatus Set(std::size_t index, const BiquadDesign<T, Coefficient, Shape>&)` | Applies a run-time design to one section. An index out of range stops the program (`SystemAssert`). A refused design returns `ResultStatus::outOfRange` and keeps the section it had. |
| `T Process(T input)` | One sample through all sections in order. |
| `void Reset()` | Clears the history of every section. |

```cpp
#include <Utilities/Math/Filter/BiquadCascade.h>

float Filter(float input) {
	BiquadCascade<float, 2> runTime;
	runTime.Set(0, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(0.5411961));
	runTime.Set(1, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(1.3065630));
	return runTime.Process(input);
}
```

A reset of the cascade, for example after a NaN input:

```cpp
#include <Utilities/Math/Filter/BiquadCascade.h>

void Clear(BiquadCascade<float, 2>& runTime) {
	runTime.Reset();
}
```

## Accuracy

The Butterworth of order four with the pre-warp at the cut-off has the magnitude `|H(f)| = 1 / sqrt(1 + (tan(pi f / fs) / tan(pi f0 / fs))^8)`. `TestBiquadCascade` checks the float cascade's response at 5, 10, 20, 50 and 100 Hz against this closed form to 0.01 dB (the float error is far below that), and |H(f0)| = 1/sqrt(2) to 1e-5.

The run-time cascade (float design) and the constant cascade (double design) agree to 1e-5 on a 10 Hz and 30 Hz input over 1000 samples. The bound follows from the float rounding of the coefficients: the Butterworth poles have radius 0.94, so the output sensitivity is of order 1 / (1 - 0.94) = 17 times the coefficient rounding of about 6e-8.

The IQ<24> cascade agrees with the double cascade of the same design to 1e-4 on a multitone over 2000 samples (two sections; the bound of one section is in [Biquad](Biquad.md)).
