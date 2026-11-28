# FirstOrderSection

A first-order section with input history: `y[n] = b0 x[n] + b1 x[n-1] - a1 y[n-1]`, with the coefficients of a Tustin design (see [Discretize](Discretize.md)). It is not `LowPassFilter`, which is the backward-Euler one-pole and keeps no input history.

```cpp
#include <Utilities/Math/Filter/FirstOrderSection.h>
```

## Usage

```cpp
FirstOrderSection<float> section;
section.Set(Discretize::TustinFirstOrder<float>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));
float output = section.Process(input);

FirstOrderSection<IQ<24>> fixedPoint;
fixedPoint.Set(Discretize::TustinFirstOrder<IQ<24>>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));
IQ<24> fixedOutput = fixedPoint.Process(IQ<24>::FromFloat(input));
```

| Member | Description |
|---|---|
| `Set(const Discretize::FirstOrderCoefficients<T>&)` | Sets the coefficients; the state is kept. |
| `T Process(T input)` | One sample. |

A floating-point section keeps one sum (the transposed direct form II); an IQ section keeps the input and output (the direct form I). The signal type must hold magnitudes up to 20.

## Accuracy

A step through the 10 Hz low-pass settles to 1 within 1e-5. The steady amplitude of a 10 Hz sine is 1/sqrt(2) within 1e-4. The IQ<24> section agrees with the float section with the same design within 1e-5 on a multitone of amplitude 0.75 over 2000 samples.
