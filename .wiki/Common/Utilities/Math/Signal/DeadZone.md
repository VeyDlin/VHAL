# DeadZone

The dead zone: a continuous, memoryless function that is zero inside a window and passes the excess outside it.

```cpp
#include <Utilities/Math/Signal/DeadZone.h>
```

```cpp
#include <Utilities/Math/Signal/DeadZone.h>

float Symmetric(float input) {
	return DeadZone<float>(input, -0.5f, 0.5f);   // symmetric, half-width 0.5 on each side
}

float Asymmetric(float input) {
	return DeadZone<float>(input, -0.2f, 1.0f);   // asymmetric window
}
```

`DeadZone<T>(x, lower, upper)` returns `x - upper` above the window, `x - lower` below it, and 0 inside. A symmetric zone of half-width d is `lower = -d, upper = d`, which gives `sign(x) max(|x| - d, 0)`.

The precondition `lower <= upper` is documented, not checked: the function is on hot paths and has no exception path.

It is constexpr, so a constant argument is evaluated by the compiler:

```cpp
#include <Utilities/Math/Signal/DeadZone.h>

constexpr float kOutput = DeadZone<float>(0.75f, -0.5f, 0.5f);   // 0.25
```

## Accuracy

`TestDeadZone` checks both windows on a grid of 401 and 601 points against the closed form in double, with the float input as the exact argument (bound 1e-6; the subtractions are exact to a few ulp). It checks the continuity at each edge, and checks the IQ<16> form against the double closed form of the same quantized values. The subtractions of IQ<16> values are exact, so the error is zero; the bound is 1e-6.

## Size

Asymmetric float window (-0.2, 1.0): 56 bytes of text and no RAM on Cortex-M4, 2872 bytes on M0+ (soft float) (`Filter/.test/size/Size.cmake`, case 9).
