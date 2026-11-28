# BiquadCascade

A chain of second-order sections (see [Biquad](Biquad.md)). `CascadeDesign` builds the sections of a constant chain, and `FixedBiquadCascade` computes them in the compiler; `BiquadCascade` takes its sections at run time.

```cpp
#include <Utilities/Math/Filter/BiquadCascade.h>
```

## CascadeDesign

`CascadeDesign<T, Coefficient = T, Count = 0>`: the section count grows in the type with each `Add`.

| Member | Description |
|---|---|
| `Add(BiquadDesign)` | Appends a section, computed in double. Returns the design with one more section. |
| `Coefficients()` | The sections, as an array. |
| `sectionCount` | The number of sections. |

## FixedBiquadCascade

```cpp
using ButterworthFixed = FixedBiquadCascade<+[] {
	return CascadeDesign<float>()
		.Add(BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(0.5411961))
		.Add(BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(1.3065630));
}>;

ButterworthFixed filter;
float output = filter.Process(input);
```

A chain with no section does not compile (`at least one section`).

## BiquadCascade

`BiquadCascade<T, Sections, Coefficient = T>`.

| Member | Description |
|---|---|
| `Set(std::size_t index, const Section&)` | Sets one section. An index out of range stops the program (`SystemAssert`). |
| `Process(T input)` | One sample through all sections in order. |

```cpp
BiquadCascade<float, 2> runTime;
runTime.Set(0, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(0.5411961).Coefficients());
runTime.Set(1, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(1.3065630).Coefficients());
float output = runTime.Process(input);
```

## Accuracy

The Butterworth of order four with the pre-warp at the cut-off is exact in magnitude: `|H(f)| = 1 / sqrt(1 + (tan(pi f / fs) / tan(pi f0 / fs))^8)`. `TestBiquadCascade` measures the response at 5, 10, 20, 50 and 100 Hz against this closed form to 0.01 dB (the float error is far below that), and |H(f0)| = 1/sqrt(2) to 1e-5. The run-time cascade and the constant cascade agree within 1e-5 on a 10 Hz and 30 Hz input. The IQ<24> cascade agrees with the double cascade within 1e-4 on a multitone over 2000 samples.
