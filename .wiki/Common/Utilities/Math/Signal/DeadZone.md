# DeadZone

The dead zone: a continuous, memoryless function that is zero inside a window and passes the excess outside it.

```cpp
#include <Utilities/Math/Signal/DeadZone.h>
```

```cpp
float output = DeadZone<float>(input, -0.5f, 0.5f);   // symmetric, width 0.5 on each side
float output2 = DeadZone<float>(input, -0.2f, 1.0f);  // asymmetric
```

`DeadZone<T>(x, lower, upper)` returns `x - upper` above the window, `x - lower` below it, and 0 inside. A symmetric zone of half-width d is `lower = -d, upper = d`, which gives `sign(x) max(|x| - d, 0)`.

The precondition `lower <= upper` is documented, not checked: the function is on hot paths and has no exception path.

It is constexpr, so a constant argument is evaluated by the compiler.

## Accuracy

`TestDeadZone` checks both windows on a grid of 401 and 601 points against the closed form (bound 1e-6 for float; the subtractions are exact to a few ulp), checks the continuity at each edge, and checks the IQ<16> form against the float form of the same quantized values.

## Size

Asymmetric float window: 44 bytes of text on Cortex-M4 and no RAM (2868 bytes on M0+, soft float).
