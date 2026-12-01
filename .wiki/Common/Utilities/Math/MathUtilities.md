# MathUtilities

Header-only helpers in `MathUtilities` for random integer values, min/max updates, and linear interpolation or extrapolation.

```cpp
#include <Utilities/Math/MathUtilities.h>
```

## Random

`Random(type a, type b)` returns a value using `rand() % (b - a + 1)`, offset by `a`. Integral types only: the template has a
`requires std::integral<type>` constraint, so a fixed-point type such as `IQ<16>` (or a float) does not compile, and the compiler
reports the failed constraint at the call. Pass bounds with `a <= b`, and ensure `b - a + 1` does not overflow or become zero.

```cpp
int value = MathUtilities::Random(1, 10);
```

## SetMin and SetMax

These functions update a data variable only when the candidate value crosses it:

- `SetMin(data, value)` assigns `value` when `value < data`.
- `SetMax(data, value)` assigns `value` when `value > data`.

The data and candidate may have different types, provided the comparison and assignment are valid. The comparison uses the original candidate; assignment converts it to the data variable's type.

When the data and the candidate are both integer types (`bool` excluded), the comparison uses `std::cmp_less` and `std::cmp_greater`. These compare the mathematical values, so a negative signed candidate is less than any unsigned data value. The assignment still converts the candidate, so a negative value assigned to an unsigned variable wraps around.

```cpp
float lowerBound = 5.0f;
MathUtilities::SetMin(lowerBound, 3); // lowerBound becomes 3.0f

float upperBound = 5.0f;
MathUtilities::SetMax(upperBound, 7); // upperBound becomes 7.0f

unsigned int count = 3u;
MathUtilities::SetMin(count, -1); // -1 < 3, so count becomes 4294967295u (wrapped)
```

## Interpolation and Extrapolation

Both functions calculate the linear value at `x2` from the points `(x0, y0)` and `(x1, y1)`. They do not clamp `x2` to the interval between `x0` and `x1`; values outside that interval extrapolate the same line.

The input x-coordinates must differ (`x0 != x1`); this is a precondition and is not checked.

```cpp
float midpoint = MathUtilities::Interpolation(0.0f, 10.0f, 4.0f, 18.0f, 2.0f);
float extended = MathUtilities::Extrapolation(0.0f, 10.0f, 4.0f, 18.0f, 6.0f);
```

All arguments and the return value use one deduced type. Use floating-point arguments when the result needs fractional precision.

For integral types of up to 64 bits, signed or unsigned, every intermediate value is exact: the differences are computed without overflow, the product is 128 bits wide, and the division truncates toward zero. The 128-bit arithmetic is written in portable code, so no `__int128` is needed. A result outside the range of the argument type saturates to that type's minimum or maximum; it does not wrap.

```cpp
int32_t low = MathUtilities::Interpolation<int32_t>(INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX, 0); // 0
uint64_t high = MathUtilities::Extrapolation<uint64_t>(0u, 0u, 1u, UINT64_MAX, 2u);                 // UINT64_MAX (saturated)
```

For `IQ` types, the same formula runs on the raw `int32` values, with a 64-bit intermediate. The raw values share one scale, so the result is exact apart from the final rounding. The quotient is rounded to nearest, with ties away from zero, and then added to `y0`. The result saturates to the range of the IQ type. Float arguments keep the plain floating-point formula.

```cpp
using Q16 = IQ<16>;
Q16 twoThirds = MathUtilities::Interpolation(Q16(0), Q16(0), Q16(3), Q16(1), Q16(2)); // 2/3, raw 43691
Q16 battery = MathUtilities::Interpolation(Q16(3.6), Q16(10), Q16(3.7), Q16(25), Q16(3.65)); // 17.5
```

## Sign

`MathUtilities::Sign(value)` returns -1, 0 or 1 in the type of the value. The sign of zero is zero, and the sign of a value is the same at any magnitude. The control blocks that need a sign (the friction torque, for one) call this function, so no block keeps its own.

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/MathUtilities.h>

float Direction(float speed) {
	return MathUtilities::Sign(speed);
}

iq24 DirectionIq(iq24 speed) {
	return MathUtilities::Sign(speed);
}
```
