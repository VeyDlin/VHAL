# Splines

`Common/Utilities/Math/Robotics/Spline/Quintic.h`: a point-to-point quintic segment. The position, the velocity and the acceleration
are given at both ends, and the segment is a polynomial of degree five in time. Units are the units of the position, per second and
per second squared.

The number type is `float` or `double`. The segment has no option, so it is a plain class: there is no builder, and the one
configuration is the class itself.

## Configuration

The segment is used directly; no `using` with a builder is needed.

```cpp
#include <Utilities/Math/Robotics/Spline/Quintic.h>


Robotics::Spline::QuinticSegment<double> segment;
```

## Members

### BoundaryState

The position, velocity and acceleration at one end of the segment. An aggregate, so it is written with braces.

```cpp
#include <Utilities/Math/Robotics/Spline/Quintic.h>


Robotics::Spline::BoundaryState<double> start{0.0, 0.0, 0.0};
Robotics::Spline::BoundaryState<double> end{1.0, 0.0, 0.0};
```

### Plan

Plans the segment from `start` to `end` in `duration` seconds. A duration that is not positive returns `invalidParameter`, and the
previous plan is kept.

```cpp
#include <Utilities/Math/Robotics/Spline/Quintic.h>
#include <Utilities/Result/ResultStatus.h>


ResultStatus PlanMove(Robotics::Spline::QuinticSegment<double>& segment) {
	Robotics::Spline::BoundaryState<double> start{0.0, 0.0, 0.0};
	Robotics::Spline::BoundaryState<double> end{1.0, 0.0, 0.0};
	return segment.Plan(start, end, 2.0);
}
```

### At

Returns the position, velocity and acceleration at a time from the start of the segment, as a `Motion::ProfileState`. The time is
clamped to the segment: a time before the start gives the start state, and a time after the end gives the end state. Before the
first `Plan`, the zero state is returned.

```cpp
#include <Utilities/Math/Robotics/Spline/Quintic.h>


Motion::ProfileState<double> Sample(const Robotics::Spline::QuinticSegment<double>& segment) {
	return segment.At(0.7);
}
```

## Equations

Let the segment run from time 0 to time `T`, with the boundary values `x0, v0, a0` at 0 and `x1, v1, a1` at `T`. Write the
polynomial as `x(t) = c0 + c1 t + c2 t^2 + c3 t^3 + c4 t^4 + c5 t^5`.

Derivation:

1. At `t = 0`: `x(0) = c0 = x0`, `x'(0) = c1 = v0`, `x''(0) = 2 c2 = a0`, so `c0 = x0`, `c1 = v0`, `c2 = a0 / 2`.
2. Let `D = x1 - x0 - v0 T - a0 T^2 / 2`, `E = v1 - v0 - a0 T`, `F = a1 - a0`. The three conditions at `t = T` become
   `c3 T^3 + c4 T^4 + c5 T^5 = D`, `3 c3 T^3 + 4 c4 T^4 + 5 c5 T^5 = E T`, and `6 c3 T^3 + 12 c4 T^4 + 20 c5 T^5 = F T^2`.
3. Write `u = c3 T^3`, `v = c4 T^4`, `w = c5 T^5`. Subtracting three times the first equation from the second gives
   `v + 2 w = E T - 3 D`; subtracting six times the first from the third gives `6 v + 14 w = F T^2 - 6 D`.
4. Eliminating `v`: `2 w = F T^2 - 6 E T + 12 D`, so `w = (F T^2 - 6 E T + 12 D) / 2`. Then `v = E T - 3 D - 2 w = 7 E T - 15 D - F T^2`,
   and `u = D - v - w = 10 D - 4 E T + F T^2 / 2`.
5. Dividing by `T^3`, `T^4` and `T^5`, and substituting `D`, `E`, `F`, gives the coefficients:

```text
c3 = (20 x1 - 20 x0 - (8 v1 + 12 v0) T - (3 a0 - a1) T^2) / (2 T^3)
c4 = (30 x0 - 30 x1 + (14 v1 + 16 v0) T + (3 a0 - 2 a1) T^2) / (2 T^4)
c5 = (12 x1 - 12 x0 - (6 v1 + 6 v0) T + (a1 - a0) T^2) / (2 T^5)
```

The velocity is `x'(t) = c1 + 2 c2 t + 3 c3 t^2 + 4 c4 t^3 + 5 c5 t^4` and the acceleration is
`x''(t) = 2 c2 + 6 c3 t + 12 c4 t^2 + 20 c5 t^3`. The segment is evaluated in Horner form.

The polynomial's first and second derivatives at the ends are the boundary values by construction, so the segment is continuous in
position, velocity and acceleration with a neighbouring segment that has the same boundary values.

## Tests

`.test/TestQuinticSegment.cpp`: the boundary values at both ends to `1e-12`; the velocity and the acceleration against central
differences of the position and the velocity, with the bounds `h^2 M / 6` plus the rounding term, derived in the test comment; a
duration that is not positive, refused, with the previous plan kept; and the clamp of the time to the segment.

## Cost

Size of the segment, float, linked with the entry of the size test and minus the entry alone (bytes of flash; the RAM of the block is
zero): 276 on Cortex-M4 with the hard-float ABI, and 3024 on Cortex-M0+ with software float. The probes are
`.test/size/m4_quintic.cpp` and `.test/size/m0_quintic.cpp`, and the robotics size test prints the table.
