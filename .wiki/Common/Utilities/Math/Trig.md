# Trig

Sine, cosine, two-argument arctangent, arcsine and arccosine, in radians, for `float` and `double`. Header: `Common/Utilities/Math/Trig.h`.

```cpp
#include <Utilities/Math/Trig.h>

float Oscillation(float phase) {
	return Sin(phase) + Cos(phase);
}
```

## Why

The C library's `std::sin` and `std::cos` of `float` cost about 4.4 KB of text on a Cortex-M4 with a hard FPU, and `std::atan2`, `std::asin` and `std::acos` set `errno` for their domain errors, which pulls its state into the image. The `float` forms here call no function of the library and set no `errno`. A `double` takes the library: a `double` user has chosen the precision and pays for it.

## Functions

Every function is a template on `std::floating_point`. The argument of the trigonometric functions is in radians.

| Function | Result | Float form | Double |
|---|---|---|---|
| `Sin(x)` | sine of `x` | reduction and Taylor polynomials | `std::sin` |
| `Cos(x)` | cosine of `x` | reduction and Taylor polynomials | `std::cos` |
| `Atan2(y, x)` | angle of the point `(x, y)` in `(-pi, pi]` | ratio and Taylor series of arctangent | `std::atan2` |
| `Asin(x)` | angle in `[-pi/2, pi/2]` whose sine is `x` | `Atan2` of `|x|` and the root of `(1 - |x|)(1 + |x|)` | `std::asin` |
| `Acos(x)` | angle in `[0, pi]` whose cosine is `x` | `Atan2` of the root and `x` | `std::acos` |

```cpp
#include <Utilities/Math/Trig.h>

float HeadingDegrees(float y, float x) {
	return Atan2(y, x) * (180.0f / 3.14159265f);
}
```

```cpp
#include <Utilities/Math/Trig.h>

float ElevationFromRatio(float ratio) {
	return Asin(ratio);
}
```

```cpp
#include <Utilities/Math/Trig.h>

float ClimbAngle(float cosine) {
	return Acos(cosine);
}
```

## Float forms

- Sine and cosine: the argument is reduced by `k pi/2` with a Cody-Waite split of `pi/2` into three parts, so the reduced angle is in `[-pi/4, pi/4]`. A Taylor polynomial gives the sine (to `r^9`) or the cosine (to `r^10`), and the quadrant gives the sign. The reduction is exact for `|x|` below about `2.5e4`. Beyond about `1.6e6` the argument is clamped before the reduction: the result is in `[-1, 1]` but is not the sine of `x`. NaN and infinity give NaN.
- Atan2: the special values of the C standard's Annex F are returned first. Otherwise `t = min(|y|, |x|) / max(|y|, |x|)` is in `[0, 1]`. For `t` above `tan(pi/8) = sqrt2 - 1`, `atan(t) = pi/4 + atan((t - 1) / (t + 1))`, which brings the argument into `[-0.1716, 0]`. The Taylor series of arctangent to `t^19` gives the value (its omitted tail is below `4.3e-10`). The quadrant is added with the float value of `pi`, `pi/2` or `pi/4`.
- Asin and Acos: with `c = sqrt((1 - |x|)(1 + |x|))`, `asin(x) = sign(x) atan2(|x|, c)` and `acos(x) = atan2(c, x)`. The factor `1 - |x|` is exact for `|x|` at least one half, so the root has no cancellation near `+-1`. `|x| > 1` and NaN give NaN.

The root is taken by [SquareRoot](SquareRoot.md): the hardware square root where the target has one, so no library call on a Cortex-M4 or a RISC-V with F.

## Results

| Input | Result |
|---|---|
| `Atan2(+0, x)`, `x > 0` or `+0` | `+0` |
| `Atan2(-0, x)`, `x > 0` or `+0` | `-0` |
| `Atan2(+0, x)`, `x < 0` or `-0` | `+pi` |
| `Atan2(-0, x)`, `x < 0` or `-0` | `-pi` |
| `Atan2(y, +0)`, `y != 0` | `+-pi/2`, the sign of `y` |
| `Atan2(+-inf, +inf)` | `+-pi/4` |
| `Atan2(+-inf, -inf)` | `+-3pi/4` |
| `Atan2(+-inf, x)`, `x` finite | `+-pi/2` |
| `Atan2(y, +inf)`, `y` finite | `+-0` |
| `Atan2(y, -inf)`, `y` finite | `+-pi` |
| `Sin(+-0)` | `+-0` |
| `Asin(+-0)` | `+-0` |
| `Asin(+-1)` | `+-pi/2` |
| `Acos(1)` | `+0` |
| `Acos(-1)` | `+pi` |
| `Asin`, `Acos` of `|x| > 1`, infinity or NaN | NaN |
| `Sin`, `Cos` of infinity or NaN | NaN |

## Accuracy

The bounds are absolute, in radians, against the exact value of the `float` input. `u = 2^-24` is the rounding unit of `float`. The sweeps are in `.test/TestTrig.cpp`.

| Function | Bound | Derivation | Measured worst on the host |
|---|---|---|---|
| `Sin`, `Cos` | 8.8e-8 on `[-1e4, 1e4]`, 3.2e-8 at multiples of `pi/2` | the measured bounds of the algorithm, with a margin of 0.02e-7 | 8.46e-8 (`Sin`) and 8.52e-8 (`Cos`) on `[-1e4, 1e4]`; 2.98e-8 at multiples of `pi/2` |
| `Atan2` | 5e-7 | 4.4e-7 for the worst path: the ratio `u/2`, the reduction `0.52u`, `pi/4` and its final rounding `5.2e-8`, the polynomial `2u`, and `pi` with its final subtraction `2.1e-7` | 2.76e-7 on magnitudes `1e-30` to `1e30`, all signs, and the unit circle |
| `Asin` | 6e-7 | 5e-7 of `Atan2` and `7.5e-8` from the root (its relative error is at most `2.5u`, and `|x| c <= 1/2`) | 1.63e-7 on `[-1, 1]`, the ends, and every 1021st bit pattern of `[0, 1]` |
| `Acos` | 6e-7 | 5e-7 of `Atan2` and `7.5e-8` from the root | 2.71e-7, the same sweep |

The `Sin` and `Cos` sweeps cover every float argument of the steps over `[-1e4, 1e4]`, the multiples of `pi/2`, a fine sweep on `[-8, 8]`, and the domain edge `[1e4, 2.5e4]`. The `Atan2` sweep is a grid of magnitudes from `1e-30` to `1e30` in steps of a twentieth of a decade, in all four sign combinations, and the unit circle at three radii. The `Asin` and `Acos` sweeps cover `[-1, 1]` with step `1e-5`, every float in `[1 - 2^-10, 1]` and its negative, and every 1021st bit pattern of `[0, 1]` with both signs.

## Image cost

The cost is the program minus a baseline program with the same entry and no call (`float`, `-Os`, the hard FPU of a Cortex-M4 and no FPU on a Cortex-M0+). RAM is data plus bss.

| Function (`float`) | M4 text | M4 RAM | M0+ text | M0+ RAM | C library, M4 text | C library, M0+ text |
|---|---:|---:|---:|---:|---:|---:|
| `Sin` and `Cos` | 432 | 0 | 4224 | 0 | 4388 | 8664 |
| `Atan2` | 400 | 0 | 4912 | 0 | 900 | 5368 |
| `Asin` and `Acos` | 672 | 0 | 5424 | 0 | 1425 (`errno` 392) | 6304 (`errno` 392) |

The M0+ forms use the software square root and the soft-float library of the compiler, so their text is close to the library's. The `Atan2` saving is on the Cortex-M4.

## Sine and cosine domain

The error of the sine and cosine stays at the 8.5e-8 level up to about `2.5e4`. Between `2.5e4` and `2.6e4` it rises to about `5e-7`, and it keeps growing with `|x|`. Beyond about `1.6e6` the argument is clamped before the reduction, so the result stays in `[-1, 1]` but is not the sine of `x`. NaN and infinity give NaN. On a Cortex-M4 at `-O2` the static count is 74 instructions for `Sin` and 68 for `Cos` with the checks for NaN and for the argument range (49 and 51 without them), with no call.

## Host

The host runs the same code: the `float` forms are these functions and not the host's library. The `double` instances are the library on every target.
