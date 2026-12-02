# TurnTrig

`Utilities/Math/TurnTrig.h`: the sine, cosine and two-argument arctangent of an angle in turns, the unit of the field oriented control and
of the robotics angles. One turn is a full cycle, so a quarter turn is a right angle.

```cpp
#include <Utilities/Math/TurnTrig.h>


float QuarterSine() {
	return TurnTrig::Sin<float>(0.25f);
}
```

## Number types

`TurnTrig::Sin<T>(turns)` and `TurnTrig::Cos<T>(turns)` take a `float`, a `double` or an `IQ<Q>`:

```cpp
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/TurnTrig.h>


iq24 QuarterSineIq() {
	return TurnTrig::Sin<iq24>(iq24(0.25f));
}
```

- An `IQ<Q>` takes the binary-phase table of `IQTrig.h`: the raw value shifts to the 32-bit phase, one turn being `2^32`, with no
  multiply.
- A `float` takes the sine and cosine of `Trig.h`, whose absolute error is at most `9.5e-8` rad: no C library call and no `errno`.
  The `LibraryTrig` template argument, `Sin<T, true>` or `Cos<T, true>`, takes the C library instead.
- A `double` takes the C library.

## The arctangent in turns

`TurnTrig::Atan2<T>(y, x)` is the two-argument arctangent of the point `(x, y)` in turns: the radian value of `Atan2` of `Trig.h`
divided by two pi. A quarter turn is a right angle, and `Atan2(0, 1)` is zero.

```cpp
#include <Utilities/Math/TurnTrig.h>


float Direction(float y, float x) {
	return TurnTrig::Atan2<float>(y, x);
}
```

## The constants

`TurnTrig::TwoPi<T>()` is two pi in the number type, the radian angle of one turn. `TurnTrig::Phase<T>(turns)` is the binary phase of an
`IQ` turn value, `2^32` being one turn.

## Error

The float sine and cosine have the bound of `Trig.h`, `9.5e-8` rad, at an angle of at most `2.5e4` rad. The float arctangent has the
bound of `Trig.h`, `5e-7` rad, which is `8e-8` turn. The double takes the library. The host test `TestTurnTrig.cpp` checks the float and
double forms against the C library and the exact quarter turns of the IQ table.

## Size

The functions are inlined at each call. The float sine and cosine bring in the polynomials of `Trig.h` (the FOC size table states their
cost in the loops); the IQ forms are the table of `IQTrig.h` with no multiply.
