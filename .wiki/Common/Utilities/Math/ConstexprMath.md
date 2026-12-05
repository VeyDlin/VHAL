# ConstexprMath

Constexpr tangent, exponential, logarithm and cube root for the designs that need them at compile time and at run time. The functions use only the arithmetic of their argument's type, so no libm code is linked for them.

```cpp
#include <Utilities/Math/ConstexprMath.h>
```

Both functions take a `std::floating_point` argument (`float` or `double`) and return that type. They are templates on the type, so a call with a `double` argument is computed in `double`.

## Tangent

`ConstexprMath::Tangent<T>(x)` returns tan(x) for x in (-pi/2, pi/2). Below pi/4 it is sin(x) / cos(x) from Taylor series. Above pi/4 it is cos(y) / sin(y) with y = pi/2 - x. The filter designs use x = pi f / fs with f below fs / 4, so their arguments stay below pi/4.

A call with a constant argument is evaluated by the compiler:

```cpp
#include <Utilities/Math/ConstexprMath.h>

constexpr float tanHalf = ConstexprMath::Tangent<float>(0.5f);
```

Accuracy: the relative error against `std::tan` is below 2e-6 for `float` and below 1e-13 for `double` over (0, 1.4]. The measured maxima are 4e-7 and 7e-16 (float over (0, pi/4] and (pi/4, 1.4], double over (0, 1.4]).

## Exponential

`ConstexprMath::Exponential<T>(x)` returns e^x. The argument is split as x = k ln 2 + r with |r| <= ln 2 / 2. The series for e^r is summed by Horner's rule, and 2^k is an exact power of two (the factor 2^k is applied in one multiplication, with k - 1 in the power). The split of ln 2 is Cody-Waite, so the reduction adds no visible error.

```cpp
#include <Utilities/Math/ConstexprMath.h>

constexpr double tenDb = ConstexprMath::Exponential<double>(2.302585092994046); // about 10
```

Accuracy: the relative error against `std::exp` is below 1e-6 for `float` and below 1e-14 for `double` over |x| <= 80. The measured maxima are 1e-7 (float over [-80, 80]) and 3e-16 (double over [-80, 80]).

Beyond |x| <= 80 the same bounds hold wherever the result is normal, because the reduction error does not depend on k. Every argument has a defined result:

| Argument | Result |
|----------|--------|
| NaN | NaN (the same NaN) |
| +infinity, or x above 128 ln 2 for `float` (88.72) and 1024 ln 2 for `double` (709.78) | +infinity |
| -infinity, or x below -126 ln 2 for `float` (-87.34) and -1022 ln 2 for `double` (-708.40) | 0 |

Between those limits the result is normal, so the function never returns a subnormal number: the zero below the limit is a choice, and the true value there lies below the smallest normal number.

```cpp
#include <Utilities/Math/ConstexprMath.h>

constexpr float overflowed = ConstexprMath::Exponential<float>(89.0f);  // +infinity
constexpr double underflowed = ConstexprMath::Exponential<double>(-709.0); // 0
```

## Logarithm

`ConstexprMath::Logarithm<T>(x)` returns ln(x). The argument is scaled by an exact power of two into [1/sqrt(2), sqrt(2)), where ln(m) = 2 atanh((m - 1) / (m + 1)) and the odd-power series of atanh is summed by Horner's rule. The range is centred on one, so a value near one does not lose its digits to a cancellation with the exponent term.

```cpp
#include <Utilities/Math/ConstexprMath.h>

constexpr double lnTen = ConstexprMath::Logarithm<double>(10.0); // 2.302585092994046
```

Accuracy: the relative error against `std::log` is below 1e-6 for `float` and below 1e-14 for `double` over every positive finite argument. The measured maxima are 1.7e-7 and 3.8e-16. A NaN or a negative argument returns NaN, zero returns -infinity, and a positive infinity returns +infinity.

## CubeRoot

`ConstexprMath::CubeRoot<T>(x)` returns the real cube root of x. The magnitude is scaled by exact powers of 8 into [1, 8), Newton's iteration g = (2g + m / g^2) / 3 runs to the rounding of the type, and the power of two is applied after the root. A zero returns zero, a negative x returns the negative root, and a NaN or an infinity is returned unchanged.

```cpp
#include <Utilities/Math/ConstexprMath.h>

constexpr double three = ConstexprMath::CubeRoot<double>(27.0);
```

Accuracy: the relative error against `std::cbrt` is below 1e-6 for `float` and below 1e-14 for `double`, at the extremes of the type too. The measured maxima are 1.1e-7 and 2.2e-16.

## Expm1

`ConstexprMath::Expm1<T>(x)` returns e^x - 1, without the loss of digits that e^x - 1 has for small x. For |x| <= 1/2 it is x times the series (e^x - 1) / x = sum of x^n / (n + 1)!, cut after x^14 and summed by Horner's rule. The truncation is at most x^15 / 16! relative to the sum, about 1e-18 at |x| = 1/2. Above 1/2 in magnitude it is `Exponential(x) - 1`, which has no cancellation there.

Accuracy: the relative error against `std::expm1` is below 2e-15 for `double` over [-1/2, 1/2] and below 1e-13 over [-3, 3] outside it (the error of `Exponential`), and below 2e-6 for `float` over [-1/2, 1/2]. The measured maxima are 4.4e-16 (double, [-1/2, 1/2]), 1.2e-7 (float, [-1/2, 1/2]) and 4.4e-16 (double, [1/2, 3]).

## Sine and Cosine

`ConstexprMath::Sine<T>(x)` and `Cosine<T>(x)` are the sine and the cosine of any finite x with |x| below 2^20. The argument is reduced to r = x - k pi / 2 with |r| <= pi / 4, and the quadrant k mod 4 selects the series of the `Tangent` helpers.

Accuracy: the absolute error is below 1e-15 for `double` over |x| <= 2 pi. The reduction subtracts k times pi / 2 rounded to the type, an error of at most 4 half ulps of pi / 2 (4.4e-16) for |x| <= 2 pi, and the series add a rounding of about 3e-16. The measured maximum is 3.3e-16. For `float` the measured bound is 2e-6.

## SquareRoot

`ConstexprMath::SquareRoot<T>(x)` scales x by exact powers of 4 into the mantissa range [1/4, 4), takes Newton's iteration from 1 on the mantissa for 16 steps, and multiplies back by the power of 2 of the scale. For x <= 0 it returns zero. Every positive finite x is scaled, subnormal ones included.

Accuracy: the relative error is below 4e-16 for `double` over [1e-6, 1e6] (measured 2.2e-16), and below 4e-16 at the extremes (the smallest subnormal, the smallest normal, the largest finite, and 2^-244, 2^-1000, 2^250, 2^300, 2^1000, 2^1023). For `float` it is below 1.2e-7 at its extremes.

## Arctangent and Arctangent2

`ConstexprMath::Arctangent<T>(x)` is atan(x) for any x. For |x| above 1 it is pi / 2 - atan(1 / x). For 0 <= x <= 1 it halves the angle twice with atan(x) = 2 atan(x / (1 + sqrt(1 + x^2))): the first reduction gives y <= tan(pi / 8) = 0.4142, the second y <= tan(pi / 16) = 0.1989, and atan(x) = 4 atan(y). The series atan(y) = y sum (-y^2)^n / (2n + 1) is cut after n = 11; with s = y^2 <= 0.0396 the omitted terms are below 1e-17.

Accuracy: the absolute error is below 1e-15 for `double` over [-100, 100] (measured 4.4e-16) and below 1e-6 for `float` (measured 2.2e-7). The error is at most one ulp of the result per reduction, as each square root is within an ulp.

`ConstexprMath::Arctangent2<T>(y, x)` is atan2(y, x) in (-pi, pi], with the branch cut on the negative x axis, as for `std::atan2`. The accuracy is that of `Arctangent` with the quotient y / x rounded once: below 1e-15 for `double` over the grid of [-3, 3]^2 in the test.

```cpp
#include <Utilities/Math/ConstexprMath.h>

constexpr double angle = ConstexprMath::Arctangent2<double>(1.0, -1.0); // 3 pi / 4
constexpr double sine = ConstexprMath::Sine<double>(3.141592653589793 / 6.0); // 0.5
```

## Where it is used

The biquad designs in `Utilities/Math/Filter/Biquad.h` take the tangent for the pre-warped frequency and the exponential for the peaking gain. The FOC observer's constants take the exponential and `Expm1` at build, and the sensorless angle's transfer table takes the sine, cosine, `Arctangent2` and `SquareRoot`, all at build time. A shape that does not use them does not link them.
