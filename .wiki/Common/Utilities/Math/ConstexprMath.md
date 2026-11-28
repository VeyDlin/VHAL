# ConstexprMath

Constexpr tangent and exponential for the designs that need them at compile time and at run time. The functions use only the arithmetic of their argument's type, so no libm code is linked for them.

```cpp
#include <Utilities/Math/ConstexprMath.h>
```

Both functions take a `std::floating_point` argument (`float` or `double`) and return that type. They are templates on the type, so a call with a `double` argument is computed in `double`.

## Tangent

`ConstexprMath::Tangent<T>(x)` returns tan(x) for x in (-pi/2, pi/2). Below pi/4 it is sin(x) / cos(x) from Taylor series. Above pi/4 it is cos(y) / sin(y) with y = pi/2 - x. The filter designs use x = pi f / fs with f below fs / 4, so their arguments stay below pi/4.

A call with a constant argument is evaluated by the compiler:

```cpp
constexpr float tanHalf = ConstexprMath::Tangent<float>(0.5f);
```

Accuracy: the relative error against `std::tan` is below 2e-6 for `float` and below 1e-13 for `double` over (0, 1.4]. The measured maxima are 4e-7 and 7e-16 (float over (0, pi/4] and (pi/4, 1.4], double over (0, 1.4]).

## Exponential

`ConstexprMath::Exponential<T>(x)` returns e^x for |x| <= 80. The argument is split as x = k ln 2 + r with |r| <= ln 2 / 2. The series for e^r is summed by Horner's rule, and 2^k is an exact power of two. The split of ln 2 is Cody-Waite, so the reduction adds no visible error.

```cpp
constexpr double tenDb = ConstexprMath::Exponential<double>(2.302585092994046); // about 10
```

Accuracy: the relative error against `std::exp` is below 1e-6 for `float` and below 1e-14 for `double` over |x| <= 80. The measured maxima are 1e-7 (float over [-80, 80]) and 3e-16 (double over [-80, 80]).

The argument outside |x| <= 80 is not checked. The result is then not guaranteed to be finite and in range.

## Where it is used

The biquad designs in `Utilities/Math/Filter/Biquad.h` take the tangent for the pre-warped frequency and the exponential for the peaking gain. A shape that does not use the exponential does not link it.
