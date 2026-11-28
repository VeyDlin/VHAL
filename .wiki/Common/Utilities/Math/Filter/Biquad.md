# Biquad

A second-order section, with the RBJ cookbook shapes: low-pass, high-pass, band-pass (0 dB peak), notch and peaking. The designs are built with `BiquadDesign`, a value that names the shape by its type. The section runs with `Biquad` (run-time coefficients), with `FixedBiquad` (constant coefficients computed by the compiler), or in a cascade (see [BiquadCascade](BiquadCascade.md)).

```cpp
#include <Utilities/Math/Filter/Biquad.h>
```

## Structures

- A floating-point type (`float`, `double`) runs the trapezoidal state-variable filter of Simper (Cytomic technical paper, 2013). Its output is `m0 x + m1 v1 + m2 v2`, with the low-pass `v2`, the band-pass `v1`, and the mixes of each shape: low-pass (0, 0, 1), high-pass (1, -k, -1), band-pass (0, k, 0), notch (1, -k, 0), peaking (1, k (A^2 - 1), 0) with k = 1/(AQ), A = 10^(dB/40). It is the bilinear transform with pre-warp of the same analogue prototype as the cookbook, so its response equals the cookbook design.
- An IQ type runs direct form I. The five products are summed in 64 bits with the rounding remainder of the previous output carried into the next sum, and the sum is rounded once per output (ties toward +infinity). The denominator is the cookbook one, and the numerator is derived from the denominator as stored in the coefficient type, so the DC gain of the stored section is 1.

The state of a floating-point section is two integrator values. An IQ section keeps two input and two output samples and the carried remainder.

## Design

`BiquadDesign<T, Coefficient, Shape>` takes the number types once. `Coefficient` defaults to `T`; an IQ signal may take IQ coefficients of its own type (`BiquadDesign<IQ<24>, IQ<27>>`). A shape has its own setters: `GainDb` exists only on `Peaking`, so `LowPass().GainDb(3.0)` is a compile error.

```cpp
#include <Utilities/Math/Filter/Biquad.h>

bool DesignFits() {
	auto design = BiquadDesign<float>()
		.LowPass()              // the shape: LowPass, HighPass, BandPass, Notch or Peaking
		.CutoffHz(100.0)        // in double; required
		.SampleHz(1000.0)       // required; the cut-off must be below SampleHz / 4
		.Quality(0.70710678);   // optional; default 1 / sqrt(2)
	return design.Fits();       // true when every coefficient fits the coefficient type
}
```

| Member | Description |
|---|---|
| `LowPass()`, `HighPass()`, `BandPass()`, `Notch()`, `Peaking()` | Choose the shape; each returns the design of that shape with the settings made so far. |
| `CutoffHz(double)` | The cut-off frequency. |
| `SampleHz(double)` | The sample rate. |
| `Quality(double)` | The quality factor Q. |
| `GainDb(double)` | The peak gain in decibels; `Peaking` only. |
| `bool Fits() const` | True when every coefficient of the run-time design fits the coefficient type (see below). |
| `bool TryCoefficients(Section&) const` | Writes the section in `SetupReal<Coefficient>` (float for float and IQ, double for double) and returns true when it fits. A refused design leaves the section unchanged. |
| `Coefficients()` | The section in `SetupReal<Coefficient>`, without the fit check. Call `Fits()` first, or use `TryCoefficients`. |
| `ExactCoefficients()` | The section computed in double. A constant design uses it, so the compiler evaluates it. |
| `ExactTrace()` | The fit of the constant design, computed in double. `FixedBiquad` refuses a design whose trace does not fit. |

A missing sample rate, a cut-off outside (0, SampleHz / 4), and a quality of zero or less stop a constant design at compile time with a named refusal (`SampleHzNotSet`, `CutoffHzOutOfRange`, `QualityNotPositive`). At run time they stop the program.

A coefficient fits when the 64-bit sum of a section stays below 2^63 with it. An IQ coefficient fits when its raw value is at most `FilterArithmetic::CoefficientRawLimit<C>()` = 858993459 raw units, which is 51.2 in value for IQ<24> and 6.4 for IQ<27>. The derivation is in `Arithmetic.h`: five products of a raw input (at most 2^31) and a raw coefficient, plus a carry below 2^(q-1), stay below 2^63 when the coefficient is at most (2^63 - 2^(q-1)) / (5 * 2^31) raw units. A floating-point coefficient fits when it is finite. A coefficient type must have a limit of at least 4 (`FilterArithmetic::ProductSumFits`), which is the case for up to 27 fraction bits. The check runs on the value computed before the conversion, so a value that would saturate is refused, not clipped.

## Biquad

`Biquad<T, Coefficient = T>` holds one section.

| Member | Description |
|---|---|
| `ResultStatus Set(const BiquadDesign<T, Coefficient, Shape>&)` | Applies a run-time design. Returns `ResultStatus::ok`, or `ResultStatus::outOfRange` when a coefficient does not fit; the coefficients then stay as they were. The state is kept. |
| `T Process(T input)` | One sample. |
| `void Reset()` | Clears the history. A NaN in a floating-point state would otherwise stay there. |

```cpp
#include <Utilities/Math/Filter/Biquad.h>

float Filter(float input) {
	Biquad<float> filter;
	ResultStatus status = filter.Set(BiquadDesign<float>().LowPass().CutoffHz(5.0).SampleHz(1000.0).Quality(0.70710678));
	if (status != ResultStatus::ok) {
		return 0.0f;
	}
	return filter.Process(input);
}
```

An IQ section with IQ coefficients:

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Filter/Biquad.h>

IQ<24> Filter(IQ<24> input) {
	Biquad<IQ<24>, IQ<27>> fixedPoint;
	fixedPoint.Set(BiquadDesign<IQ<24>, IQ<27>>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(2.0));
	return fixedPoint.Process(input);
}
```

The signal type must hold magnitudes up to 20 (`RangeAtLeast<T, 20>`), and the coefficient type a limit of at least 4 (`RangeAtLeast<C, 4>` and `ProductSumFits`). `Biquad<IQ<27>>` does not compile: IQ<27> holds magnitudes up to 16.

A refused design keeps the previous section:

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Filter/Biquad.h>

ResultStatus Refuse(Biquad<IQ<24>, IQ<27>>& filter) {
	// A 20 dB peak at 200 Hz with Q = 0.25: the numerator coefficient is 7.51, above the 6.4 of IQ<27> and below the 51.2 of IQ<24>.
	return filter.Set(BiquadDesign<IQ<24>, IQ<27>>().Peaking().CutoffHz(200.0).SampleHz(1000.0).Quality(0.25).GainDb(20.0));
}
```

## FixedBiquad

`FixedBiquad<Make>` takes a captureless function that returns the design. The section is computed in double by the compiler, and the object holds only the state. A design whose coefficient does not fit the coefficient type is a compile error: the diagnostic is the static assertion of `FitCheck<Shape, Value, Fits>`, which names the shape and the value.

```cpp
#include <Utilities/Math/Filter/Biquad.h>

using FixedNotch = FixedBiquad<+[] {
	return BiquadDesign<float>().Notch().CutoffHz(50.0).SampleHz(1000.0).Quality(30.0);
}>;

float Filter(float input) {
	FixedNotch fixed;
	fixed.Reset();
	return fixed.Process(input);
}
```

| Member | Description |
|---|---|
| `SignalType Process(SignalType input)` | One sample. |
| `void Reset()` | Clears the history. |
| `Design`, `SignalType`, `CoefficientType` | The types of the design. |

## Accuracy

Each measured value below comes from the test program or from a probe of the same code, built as the test is (`-std=c++23`, no optimisation flag). The reference of every response is the RBJ cookbook transfer function, written out in the test in double, or the double design of the same shape.

`TestBiquad` checks the response of all five shapes at 10, 100 and 300 Hz against the cookbook. The bound is 1e-5 for float (the worst shape measured 1.7e-7) and 1e-9 for double. The gains at the cut-off are checked to 1e-5 against the closed forms (|H| = Q for the low-pass and high-pass, 1 for the band-pass, 0 for the notch, 10^(dB/20) for the peak).

### Step response of the float low-pass

Q = 1/sqrt(2), a unit step, final value against 1 after 20000 samples.

| fc / fs | float final-value error | double final-value error |
|---|---:|---:|
| 0.01 | 3.6e-7 | 0 |
| 0.005 | 2.2e-6 | 2.2e-16 |
| 0.001 | 4.9e-6 | 2.1e-14 |

The test bound is 1e-5 at these three cut-offs. The overshoot at fc / fs = 0.005 is exp(-pi) = 4.32 %; the measured difference from it is 1.5e-5, and the bound is 0.3 percentage points.

### Cut-off of the stored coefficients

The cut-off that a stored section realises, found as the frequency where a low-pass with Q = 1/sqrt(2) has |H| = 1/sqrt(2), relative to the requested cut-off:

| fc / fs | double, constant | float, run time | IQ<24>/IQ<24>, run time | IQ<24>/IQ<24>, constant | IQ<24>/IQ<27>, run time | IQ<24>/IQ<27>, constant |
|---|---:|---:|---:|---:|---:|---:|
| 0.01 | 5e-15 | 1.3e-6 | -1.9e-5 | -1.9e-5 | -3.1e-6 | 4.8e-6 |
| 0.005 | 1e-15 | -1.6e-6 | 1.6e-4 | -8.2e-5 | 1.0e-5 | 1.0e-5 |
| 0.001 | -4e-15 | -1.5e-5 | 9.0e-4 | 9.0e-4 | 1.4e-4 | 1.4e-4 |

A double design shifts the cut-off by less than 1e-14. A float run-time design shifts it by the float rounding of the coefficients, which the state-variable form amplifies to 1e-6 to 2e-5 at fc / fs = 0.001. An IQ design shifts it by the rounding of the coefficients to their grid, and the shift depends on the grid position of the coefficients: at fc / fs = 0.005 the run-time and constant designs of IQ<24>/IQ<24> differ, because one raw step of a coefficient falls on the other side of a rounding boundary.

The gain at the cut-off depends on Q. The relative error of |H(fc)| against Q, for the IQ<24>/IQ<27> run-time design:

| fc / fs | Q = 0.5 | Q = 1/sqrt(2) | Q = 2 |
|---|---:|---:|---:|
| 0.01 | 5.6e-6 | -3.1e-6 | 4.4e-6 |
| 0.005 | 9.0e-6 | 1.0e-5 | -5.3e-6 |
| 0.001 | -3.0e-4 | 1.4e-4 | 3.1e-4 |

The float run-time design stays within 2.3e-5 of Q in these cases (-2.3e-5 at fc / fs = 0.001 and Q = 2). A constant design uses double, so its gain at the cut-off is exact to 1e-14.

### IQ output against the double design

A multitone of amplitude 0.25 at 0.5, 2 and 30 Hz over 4000 samples. The IQ input is the quantized value, and the double design of the same shape gives the reference. The designs are run-time designs (`Set` with the design).

| fc / fs | IQ<24>/IQ<24> | IQ<24>/IQ<27> | IQ<20>/IQ<27> |
|---|---:|---:|---:|
| 0.01 | 8.2e-6 | 1.1e-6 | 3.1e-6 |
| 0.005 | 6.3e-5 | 4.0e-6 | 5.5e-6 |
| 0.001 | 3.9e-4 | 3.5e-5 | 3.6e-5 |

The coefficient grid is the limit. At 1 Hz the stored numerator b0 of a low-pass is about 1e-5, and a step of IQ<24> is 6.0e-8, so the rounding of b0 alone moves the DC gain by up to 3e-3 (half a step over b0). The IQ<27> coefficients reduce that by a factor of 8, the ratio of their steps.

The test bounds (`TestBiquad`) are set from the analysis of the coefficient grid before the run:

- IQ<24>/IQ<24>, 10 Hz at 1 kHz, 2000 samples: bound 1e-4, measured 8.5e-6.
- IQ<20>/IQ<27>, 1 Hz at 1 kHz, 4000 samples: bound 1e-3, measured 2.0e-5, the same as the constant design.
- IQ<24>/IQ<27>, every shape at 10 Hz at 1 kHz, 2000 samples: bound 1e-5, measured up to 1.2e-6.
- A square wave through IQ<24>/IQ<27> at Q = 2 and 10 Hz: bound 1e-3.

## Size

Measured on Cortex-M4 (hard FPU) and Cortex-M0+, -Os, against a loop with no section (`Filter/.test/size/Size.cmake`, cases 1, 2, 3, 4 and 5).

| Section | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| float, trapezoidal state-variable, constant coefficients | 104 | 8 | 2452 | 8 |
| float, direct form II, constant coefficients (for comparison) | 84 | 8 | 2408 | 8 |
| IQ<24>, direct form I, constant coefficients | 228 | 28 | 376 | 28 |
| run-time design, float low-pass (Tangent) | 1036 | 40 | 5320 | 40 |
| run-time design, float peaking (Tangent and Exponential) | 1240 | 40 | 5608 | 40 |
| run-time design, IQ<24> signal and IQ<27> coefficients, low-pass | 1488 | 56 | 6748 | 56 |

The fit check and the status of the setter cost 116 bytes of text on M4 and 148 on M0+ in a run-time low-pass, measured against the same build without them. The float text on M0+ is the soft-float library.
