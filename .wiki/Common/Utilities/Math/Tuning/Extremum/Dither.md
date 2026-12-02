# DitherOscillator

The sine of a dither, for the extremum seeker and for any caller that needs a sine at a fixed number of ticks per cycle. A tick costs one multiply and one subtraction, with no trigonometric call in any number type.

```cpp
#include <Utilities/Math/Tuning/Extremum/Dither.h>
```

## Method

The sine is the second-order recurrence `s[n+1] = c s[n] - s[n-1]`, with `c = 2 cos(2 pi / P)` for a dither of `P` ticks per cycle. The coefficient and the start of the recurrence are computed at compile time from `ConstexprMath`. The recurrence is restarted at the beginning of every cycle, with the exact start: `s[0] = 0` and `s[-1] = -sin(2 pi / P)`. So the rounding of one cycle does not carry into the next, and the error is bounded per cycle (derived in `TestDitherOscillator.cpp`, from Chebyshev's form of the recurrence).

The recurrence is the one of the sines of multiples of a fixed angle (Chebyshev's recurrence of the second kind), so each value is the sine of the phase at its tick.

## Use

```cpp
#include <Utilities/Math/Tuning/Extremum/Dither.h>

using Dither = Tuning::DitherOscillator<float, 20>;

// The sine of the tick, for a dither of twenty ticks per cycle. The first tick of a cycle is zero.
float DitherAt(Dither& dither) {
	return dither.Next();
}
```

`Next()` returns the sine of the current tick and advances one tick. `Phase()` is the tick within the cycle, from zero to `P - 1`.

`Period` is an integer number of ticks, at least four. A shorter period is refused at compile time.

## Accuracy

For `P = 20` the error against the exact sine is at most `2e-5` in float and `1e-13` in double, for every tick of every cycle. The bound is `(5 P + 2) u / |sin(2 pi / P)|`, where `u` is the unit roundoff of the number type.

## Size

The state is the current and previous values and the phase, which the caller's object holds. Its flash cost is measured with the seeker's size probes, which include it.
