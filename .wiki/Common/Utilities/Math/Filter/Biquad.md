# Biquad

A second-order section, with the RBJ cookbook shapes: low-pass, high-pass, band-pass (0 dB peak), notch and peaking. The designs are built with `BiquadDesign`, a value that names the shape by its type, and the section runs with `Biquad` (run-time coefficients) or `FixedBiquad` (constant coefficients).

```cpp
#include <Utilities/Math/Filter/Biquad.h>
```

## Structures

- A floating-point type (`float`, `double`) runs the trapezoidal state-variable filter of Simper (Cytomic technical paper, 2013). Its output is `m0 x + m1 v1 + m2 v2`, with the low-pass `v2`, the band-pass `v1`, and the mixes of each shape: low-pass (0, 0, 1), high-pass (1, -k, -1), band-pass (0, k, 0), notch (1, -k, 0), peaking (1, k (A^2 - 1), 0) with k = 1/(AQ), A = 10^(dB/40). It is the bilinear transform with pre-warp of the same analogue prototype as the cookbook, so its response equals the cookbook design.
- An IQ type runs direct form I: five products summed in 64 bits with the rounding remainder of the previous output carried into the next sum, and one rounding per output (ties toward +infinity). The numerator is derived from the denominator as stored in the coefficient type, so the DC gain of the stored section is exact.

The state of a floating-point section is two integrator values; an IQ section keeps four samples and the carried remainder.

## Design

```cpp
BiquadDesign<float>()
	.LowPass()          // the shape: LowPass, HighPass, BandPass, Notch or Peaking
	.CutoffHz(100.0)    // in double; required
	.SampleHz(1000.0)   // required; the cut-off must be below SampleHz / 4
	.Quality(0.70710678) // optional; default 1 / sqrt(2)
	.Coefficients();    // the section in the setup type (run-time path)
```

`BiquadDesign<T, Coefficient, Shape>` takes the number type once. `Coefficient` defaults to `T`; an IQ signal may take IQ coefficients of its own type (`BiquadDesign<IQ<24>, IQ<27>>`). A shape has its own setters: `GainDb` exists only on `Peaking`, so `LowPass().GainDb(3.0)` is a compile error.

| Member | Description |
|---|---|
| `LowPass()`, `HighPass()`, `BandPass()`, `Notch()`, `Peaking()` | Choose the shape; each returns the design of that shape with the settings made so far. |
| `CutoffHz(double)` | The cut-off frequency. |
| `SampleHz(double)` | The sample rate. |
| `Quality(double)` | The quality factor Q. |
| `GainDb(double)` | The peak gain in decibels; `Peaking` only. |
| `Coefficients()` | The section in `SetupReal<Coefficient>` (float for float and IQ, double for double). Run-time designs use it. |
| `ExactCoefficients()` | The section computed in double. A constant design uses it, so the compiler evaluates it. |

A missing sample rate, a cut-off outside (0, SampleHz / 4), and a quality of zero or less stop a constant design at compile time with a named refusal (`SampleHzNotSet`, `CutoffHzOutOfRange`, `QualityNotPositive`); at run time they stop the program.

## Biquad

`Biquad<T, Coefficient = T>` holds one section.

| Member | Description |
|---|---|
| `void Set(const Section&)` | Replaces the coefficients. The state is kept. |
| `T Process(T input)` | One sample. |

```cpp
Biquad<float> filter;
filter.Set(BiquadDesign<float>().LowPass().CutoffHz(5.0).SampleHz(1000.0).Quality(0.70710678f).Coefficients());
```

An IQ section with IQ coefficients:

```cpp
Biquad<IQ<24>, IQ<27>> fixedPoint;
fixedPoint.Set(BiquadDesign<IQ<24>, IQ<27>>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(2.0).Coefficients());
IQ<24> output = fixedPoint.Process(IQ<24>::FromFloat(0.5f));
```

The signal type must hold magnitudes up to 20 (`RangeAtLeast<T, 20>`), and the coefficient type up to 4. `Biquad<IQ<27>>` does not compile: IQ<27> holds 16.

## FixedBiquad

`FixedBiquad<Make>` takes a captureless function that returns the design. The section is computed in double by the compiler; the object holds only the state.

```cpp
using FixedNotch = FixedBiquad<+[] {
	return BiquadDesign<float>().Notch().CutoffHz(50.0).SampleHz(1000.0).Quality(30.0);
}>;

FixedNotch fixed;
float output = fixed.Process(input);
```

| Member | Description |
|---|---|
| `Process(SignalType)` | One sample. |
| `Design`, `SignalType`, `CoefficientType` | The types of the design. |

## Accuracy

Each measured value below comes from the test program or from a probe of the same code. The reference of every response is the RBJ cookbook transfer function, written out in the test in double.

Responses: `TestBiquad` checks the measured response of all five shapes at 10, 100 and 300 Hz against the cookbook to 1e-5 for float and 1e-9 for double; the gains at the cut-off to 1e-5.

### Step response of the float low-pass

Q = 1/sqrt(2), a unit step, final value against 1 after 20000 samples.

| fc / fs | float final-value error | double final-value error |
|---|---:|---:|
| 0.01 | 3.6e-7 | 0 |
| 0.005 | 2.2e-6 | 2.2e-16 |
| 0.001 | 4.9e-6 | 2.1e-14 |

The test bound is 1e-5 at these three cut-offs. The overshoot at 0.005 is within 0.3 percentage points of exp(-pi).

### Cut-off shift of run-time designs

The cut-off that a run-time design realises, found as the frequency where a low-pass has |H| = 1/sqrt(2), against the cut-off requested (Q = 1/sqrt(2)). The shift is relative to the requested cut-off.

| fc / fs | float (SVF, SetupReal float) | IQ<24>/IQ<24> | IQ<24>/IQ<27> | IQ<20>/IQ<27> |
|---|---:|---:|---:|---:|
| 0.01 | 1.3e-6 | 4.3e-5 | 1.2e-5 | 1.2e-5 |
| 0.005 | 1.6e-6 | 8.1e-5 | 1.4e-4 | 1.4e-4 |
| 0.001 | 1.5e-5 | 6.9e-3 | 3.9e-3 | 3.9e-3 |

The float column is measured from the exact transfer function of the structure at the run-time coefficients. The IQ columns are measured from the stored direct-form coefficients. A constant design (`ExactCoefficients`) shifts the cut-off by less than 1e-13 relative.

### IQ output against the double design

Multitone of amplitude 0.25 at 0.5, 2 and 30 Hz; the IQ input is the quantized value, and the double design gives the reference.

| fc / fs | IQ<24>/IQ<24> | IQ<24>/IQ<27> | IQ<20>/IQ<27> |
|---|---:|---:|---:|
| 0.01 (4000 samples) | 1.8e-5 | 3.2e-6 | 4.8e-6 |
| 0.005 (4000 samples) | 4.5e-5 | 5.1e-5 | 5.1e-5 |
| 0.001 (4000 samples) | 7.4e-4 | 4.5e-4 | 4.5e-4 |

The test bounds are 1e-4 for IQ<24>/IQ<24> at 0.01 over 2000 samples (8e-6 measured), 1e-3 for IQ<20>/IQ<27> at 0.001 over 4000 samples (4.5e-4 measured in this build), and 1e-3 for a square wave through IQ<24>/IQ<27> at Q = 2. An earlier probe of the same IQ path gave 9.7e-4 at 0.001; the difference between the two probes is not isolated, and the current build is the one reported.

## Size

Measured on Cortex-M4 (hard FPU) and Cortex-M0+, -Os, against a loop with no section. See the table in `Filter/.test/size/Size.cmake` (the cases `1`, `2`, `3`).

| Section | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| float, trapezoidal state-variable, constant coefficients | 144 | 32 | 2520 | 32 |
| float, direct form II (the former structure) | 84 | 8 | 2408 | 8 |
| IQ<24>, direct form I, constant coefficients | 260 | 48 | 444 | 48 |

The float text cost on M0+ is the soft-float library, which both structures call.

Instructions in the sample loop (static count of the loop body of the size program, not a cycle count): float state-variable 34 per sample on M4, float direct form II 23, IQ direct form I 79 on M4 and 164 on M0+. The dynamic cycle count was not measured: there is no device or simulator in the build.
