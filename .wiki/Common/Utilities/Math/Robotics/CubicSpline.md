# CubicSpline

`Common/Utilities/Math/Robotics/Spline/Cubic.h`: an interpolating cubic spline through knots `(x_i, y_i)` with strictly increasing `x`.
The spline is twice continuously differentiable at the interior knots. One end condition is required. The storage is a template
size (`Capacity`), so there is no heap.

The number type is `float` or `double`. The solver is the Thomas algorithm of `Spline/Thomas.h`.

## Configuration

Smallest: the not-a-knot end condition, with values only.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


using Trajectory = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().NotAKnot();
}, 8>;
```

Turns on: the not-a-knot condition, and the value method. The capacity is the most knots a fit may take.

Largest: the clamped ends with the derivative methods, and a 64-knot capacity.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


using Smooth = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>()
		.Clamped(0.0, 0.0)
		.Derivatives();
}, 64>;
```

Turns on: the clamped ends (first derivative 0 at both ends), and `Derivative` and `Curvature`.

Exactly one end condition is required: `Natural()`, `Clamped(start, end)` or `NotAKnot()`. Zero or two is a compile error with the
message `Cubic: one end condition`. The capacity is at least two, and at least four for `NotAKnot`. Each condition takes its own minimum
number of knots: two for `Natural` and `Clamped`, four for `NotAKnot`.

## Members

### Natural

Selects the natural end condition: the second derivative is 0 at both ends.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


Robotics::Spline::CubicBuilder<float> builder = Robotics::Spline::CubicBuilder<float>().Natural();
```

### Clamped

Selects the clamped end condition: the first derivative is `start` at the first knot and `end` at the last knot.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


Robotics::Spline::CubicBuilder<float> builder = Robotics::Spline::CubicBuilder<float>().Clamped(0.0f, 1.0f);
```

### NotAKnot

Selects the not-a-knot end condition: the third derivative is continuous at the second and at the penultimate knot.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


Robotics::Spline::CubicBuilder<float> builder = Robotics::Spline::CubicBuilder<float>().NotAKnot();
```

### Derivatives

Declares `Derivative` and `Curvature` on the spline. Without it, neither method exists.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


Robotics::Spline::CubicBuilder<float> builder = Robotics::Spline::CubicBuilder<float>().NotAKnot().Derivatives();
```

### Fit

Fits the spline through the points. The points need strictly increasing `x`. A count below the minimum of the end condition (two for
`Natural` and `Clamped`, four for `NotAKnot`) or an unsorted `x` returns `invalidParameter`; a count above the capacity returns
`outOfRange`. A refused fit keeps the previous spline.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>
#include <Utilities/Result/ResultStatus.h>


using Trajectory = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().NotAKnot();
}, 8>;


ResultStatus FitKnots(Trajectory& curve) {
	Robotics::PlanePoint<double> knots[4] = {
		Robotics::PlanePoint<double>{0.0, 0.0},
		Robotics::PlanePoint<double>{1.0, 1.0},
		Robotics::PlanePoint<double>{2.0, 0.0},
		Robotics::PlanePoint<double>{3.0, 2.0}};
	return curve.Fit(knots);
}
```

### Value

Returns the spline at `x`. Outside the knots, the end cubic is extended. Before a successful fit, the value is zero.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


using Trajectory = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().NotAKnot();
}, 8>;


double Sample(const Trajectory& curve) {
	return curve.Value(0.75);
}
```

### Derivative

Returns the first derivative at `x`. Exists only with `Derivatives()`.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


using Smooth = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().Clamped(0.0, 0.0).Derivatives();
}, 64>;


double Slope(const Smooth& curve) {
	return curve.Derivative(0.75);
}
```

### Curvature

Returns the second derivative at `x`. Exists only with `Derivatives()`.

```cpp
#include <Utilities/Math/Robotics/Spline/Cubic.h>


using Smooth = Robotics::Spline::Cubic<+[] {
	return Robotics::Spline::CubicBuilder<double>().Clamped(0.0, 0.0).Derivatives();
}, 64>;


double Bend(const Smooth& curve) {
	return curve.Curvature(0.75);
}
```

## Equations

The unknowns are the second derivatives `sigma_i` at the knots. With `h_i = x_{i+1} - x_i` and `Delta_i = (y_{i+1} - y_i) / h_i`, the
interval `[x_i, x_{i+1}]` has the cubic

    S_i(x) = y_i + b_i t + (sigma_i / 2) t^2 + (sigma_{i+1} - sigma_i) / (6 h_i) t^3,    t = x - x_i,
    b_i = Delta_i - h_i (2 sigma_i + sigma_{i+1}) / 6.

Derivation of the conditions:

1. Continuity of `S` and `S'` at an interior knot `x_k`, written with `S''` continuous, gives for each interior knot
   `h_{k-1} sigma_{k-1} + 2 (h_{k-1} + h_k) sigma_k + h_k sigma_{k+1} = 6 (Delta_k - Delta_{k-1})`.
2. The end values are eliminated as a linear function of the neighbours, `sigma_0 = alpha + beta sigma_1 + gamma sigma_2`, and the mirror
   at the last knot.
   - Natural: `sigma_0 = 0`, so `alpha = beta = gamma = 0`.
   - Clamped with first derivative `d0`: `S'(x_0) = Delta_0 - h_0 (2 sigma_0 + sigma_1) / 6 = d0`, so
     `alpha = 3 (Delta_0 - d0) / h_0`, `beta = -1/2`, `gamma = 0`. At the last knot, `alpha = 3 (d1 - Delta_{n-2}) / h_{n-2}`,
     `beta = -1/2`.
   - Not-a-knot: continuity of `S'''`, that is of `(sigma_1 - sigma_0) / h_0 = (sigma_2 - sigma_1) / h_1`, gives
     `sigma_0 = ((h_0 + h_1) sigma_1 - h_0 sigma_2) / h_1`, so `beta = (h_0 + h_1) / h_1`, `gamma = -h_0 / h_1`, and the mirror at the
     last knot.
3. Substituting the end relation into the first and last interior equations gives a tridiagonal system in `sigma_1 .. sigma_{n-2}`:
   the first row's diagonal gains `h_0 beta` and its upper entry gains `h_0 gamma`, its right-hand side loses `h_0 alpha`; the last row
   is changed at the other end the same way. The system is diagonally dominant for every spacing that the fit accepts, so the Thomas
   algorithm needs no pivoting.

The `NotAKnot` fit needs at least four knots, so the modified first and last rows are different rows (the system has two or more
unknowns, and the not-a-knot rows reference the knots 0 to 3).

With two knots there is no interior unknown, and the spline is one cubic. `Natural` has both second derivatives 0. `Clamped` solves the
two end equations of the system above, which with `n = 2` are `2 sigma_0 + sigma_1 = 6 (Delta - d_0) / h` and
`sigma_0 + 2 sigma_1 = 6 (d_1 - Delta) / h`, with `Delta = (y_1 - y_0) / h`. Their solution is `sigma_0 = (2 r_0 - r_1) / 3` and
`sigma_1 = (2 r_1 - r_0) / 3`, where `r_0` and `r_1` are the two right-hand sides.

## Cost

The storage is four arrays of `Capacity` values: the knots' `x` and `y`, the second derivatives, and the solver's sweep. That is
`4 * Capacity * sizeof(T)` bytes per instance (128 bytes for a float spline of eight knots), held by the object: the size table
counts the image's data and bss, so an object on the stack of a probe is not in its RAM column. The clamp values and the derivative
methods are compile-time and not stored.

Size of one configuration, linked with the entry of the size test and minus the entry alone (bytes of flash):

| Configuration | Cortex-M4, hard float | Cortex-M0+, software float |
|---|---|---|
| `NotAKnot`, values only, capacity 8 | 916 | 3636 |
| `Clamped` with `Derivatives`, capacity 64 | 1092 | 3904 |

The probes are `.test/size/m4_cubic.cpp`, `m4_cubic_clamped.cpp`, `m0_cubic.cpp` and `m0_cubic_clamped.cpp`.

## Tests

`.test/TestCubic.cpp`: the interpolation at the knots; the reproduction of a cubic by the not-a-knot and the clamped splines, with the
value, the slope and the curvature; the end curvature of the natural spline; the continuity of the curvature and of the slope across
an interior knot; the minimum knots of each condition (two knots for `Natural` and `Clamped`, four for `NotAKnot`) and the refusal below
each; and the refusals (too few knots, unsorted `x`, more knots than the capacity), with the previous spline kept.
`.test/TestThomas.cpp` checks the solver on a diagonally dominant system and refuses a zero pivot.
