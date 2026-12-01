# PathFollowing

`Common/Utilities/Math/Robotics/Path/`: the path lookups (`Path.h`) and the pure pursuit (`PurePursuit.h`). A path is a span of points in
metres, a polyline. The pose is the rear axle's. Angles are in turns (W4), and the steering is positive to the left.

The number type is `float` or `double`. The output form is chosen at compile time: a curvature without a wheelbase, a steering angle
with one. The lookahead is fixed or adaptive, and only the chosen form is in the image.

## Pure pursuit

The law is Coulter's pure pursuit (1992, CMU-RI-TR-92-01), as restated in Snider (2009, CMU-RI-TR-09-08), section 2.2. The vehicle
steers on the arc that reaches the lookahead point of the path, at the distance `Ld` from the rear axle. With the lookahead point's
offset `e` in the vehicle frame, positive to the left:

- the curvature is `kappa = 2 sin(alpha) / Ld = 2 e / Ld^2` (Snider eqs. 2 and 4);
- with a wheelbase `L`, the steering angle is `delta = atan(L kappa)` (Snider eq. 3), in turns.

The adaptive lookahead is `Ld = clamp(gain v, minimum, maximum)` for the speed in m/s, as Snider's `k v` with its limits (section 2.2.1).

Smallest: a fixed lookahead, the curvature output.

```cpp
#include <Utilities/Math/Robotics/Path/PurePursuit.h>


using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>()
		.Lookahead(0.5f);
}>;
```

Turns on: a fixed lookahead of 0.5 m; the output is the curvature, since there is no wheelbase.

Largest: the lookahead from the speed (gain 0.8, limits 0.3 to 2.0 m) and the steering angle in turns (wheelbase 2.5 m).

```cpp
#include <Utilities/Math/Robotics/Path/PurePursuit.h>


using FollowAdaptive = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>()
		.AdaptiveLookahead(0.8f, 0.3f, 2.0f)
		.Wheelbase(2.5f);
}>;
```

Turns on: the lookahead from the speed, and a steering-angle output in turns.

Use, once per tick. `Track` takes the path, the rear axle's pose and the speed; the steering is then read. `Reset` sets the search for
the lookahead point back to the first segment, for a new path.

```cpp
#include <Utilities/Math/Robotics/Path/PurePursuit.h>
#include <span>


using Follow = Robotics::PurePursuit<+[] {
	return Robotics::PurePursuitBuilder<float>()
		.AdaptiveLookahead(0.8f, 0.3f, 2.0f)
		.Wheelbase(2.5f);
}>;


// The steering of this tick. A refused path or speed keeps the previous steering.
float Steer(Follow& follow, std::span<const Robotics::Point<float>> path, Robotics::PlanarPose<float> rearAxle, float speed) {
	static_cast<void>(follow.Track(path, rearAxle, speed));
	return follow.Steering();
}
```

`Track` returns:

- `ok` when the lookahead point is on a segment;
- `outOfRange` when the path ends inside the lookahead distance: the last point is the target and the steering is computed toward it;
- `invalidParameter` for a path that is not valid (fewer than two points, or two equal points in a row), or, with the adaptive lookahead,
  a negative speed. A refusal keeps the previous steering.

`SetLookahead(distance)` exists only with the fixed lookahead. A distance that is not positive is `invalidParameter`, and the previous
one is kept.

## The path lookups

`Robotics::PathCursor<T>` (in `Path.h`) is the search the block uses. `Project` gives the nearest point of the path to a position, its
segment, the signed cross-track offset (positive when the path lies to the left of the position) and the segment's direction in turns.
`Lookahead` gives the point at a distance from the position, searched from the segment of the last projection. The cursor moves forward
only, so a path that comes back near an earlier part is not taken for it; `Reset` sets it back.

## Compile errors

A configuration with neither or both of `Lookahead` and `AdaptiveLookahead` is a compile error, and so is a non-positive lookahead or
gain or minimum, a maximum below the minimum, and a non-positive wheelbase. Each message names the rule.

## Tests

`Robotics/.test/TestPurePursuit.cpp`:

- The straight path: the curvature `-2 y0 / Ld^2` of a vehicle at `(0, y0)` is exact to rounding (`y0 = 0.2`, `Ld = 0.5`: `-1.6`).
- The heading `pi/2` at the origin: the lookahead point is `(Ld, 0)` on the right, so the curvature is `-2 / Ld` (`-4`).
- The wheelbase form: `atan(L kappa) / (2 pi)` in turns (`L = 2.5`, `kappa = -0.2`).
- The adaptive lookahead at speeds that give `Ld = 0.8`, `0.3` (the minimum) and `2.0` (the maximum).
- The end of the path: `outOfRange` and the steering toward the last point.
- The refusals: a one-point path, a repeated point, a lookahead of zero or below, a negative speed. The steering is kept.
- The forward-only cursor on a path that doubles back; `Reset` restores the search.
- The closed loop of a kinematic bicycle on a straight path (below).
- The closed loop on a circle of radius 5 m (1000 vertices), started on the circle with the tangent heading: the lookahead curvature is
  exactly `1 / R` at every point of the circle, so the steady cross-track error is zero for the kinematic model. The radial error over
  20 s stays within `1e-4 m` (four chord sagittas of `2.5e-5 m`).

The closed loop integrates `x' = v cos psi`, `y' = v sin psi`, `psi' = v tan(delta) / L` (with `psi = 2 pi theta`) by the RK4 integrator
of `Simulation/Integrator.h`, at `v = 1 m/s`, `Ld = 2 m`, `L = 2.5 m`, the offset `e0 = 0.02 m` and `dt = 0.01 s`, the steering held over
each step. The linearisation `e' = v psi`, `psi' = -(2 v / Ld^2)(e + Ld psi)` has the characteristic `s^2 + (2 v / Ld) s + 2 v^2 / Ld^2`:
`omega_n = sqrt(2) v / Ld`, `zeta = 1 / sqrt(2)`. Its solution from `psi(0) = 0` is

`e(t) = e0 exp(-v t / Ld) (cos(v t / Ld) + sin(v t / Ld))`, with the envelope `|e(t)| <= sqrt(2) e0 exp(-v t / Ld)`.

The derived bound: the nonlinear terms (`sin psi - psi`, `tan delta - delta`, and the `sqrt(Ld^2 - y^2)` of the lookahead point) are of
relative order `(e0 / Ld)^2 = 1e-4` and `delta^2 / 3` with `|delta| <= L kappa <= 0.025`, and the hold of the steering over `dt` adds at most
`2e-4 dt` per step. Summed, these stay below `1e-5 m`. The test checks each step against `e(t)` to `2e-4 m` (1 % of `e0`) and the
envelope to the same bound.

## Size

Measured with `vhal_size` on Cortex-M4 (single-precision FPU) and Cortex-M0+ (software float), in bytes, the image minus the baseline
(`Robotics/.test/Size.cmake`):

| Probe | text | RAM |
|---|---|---|
| `m4_pure_pursuit_smallest` (fixed lookahead, curvature) | 988 | 392 |
| `m4_pure_pursuit_largest` (adaptive lookahead, steering angle) | 1588 | 392 |
| `m0_pure_pursuit_largest` (adaptive lookahead, steering angle) | 5044 | 392 |

The RAM is 392 bytes in each pure pursuit row and 0 in the differential drive and spline rows. Where those bytes come from is not
checked here.
