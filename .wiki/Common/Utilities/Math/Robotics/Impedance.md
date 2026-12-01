# Impedance

`Common/Utilities/Math/Robotics/Control/Impedance.h`: impedance control (force out) and admittance control (position out) of one axis.
Units are SI (metres, seconds, newtons). The number type is `float` or `double`. The class is selected by its builder; a block that is not
configured has no code in the image.

The Cartesian form through an arm's Jacobian is not in this version; the builder takes `Axis()` only.

## Sources

- Lynch and Park (2017), *Modern Robotics*, preprint of May 2017, section 11.7 (impedance control), pp. 443 to 445. Eq. 11.64 is the
  target behaviour `M x'' + B x' + K x = f_ext`; eq. 11.65 is the control law `tau = J^T (Lambda x'' + eta - (M x'' + B x' + K x))`, from
  which the one-axis laws below follow with `J = 1`. The reference form (the displacement from a reference) is the extension the book
  states on p. 443. Eq. 11.66 is the acceleration-level admittance of the book; this block uses the position-output form derived below
  instead.
- The mass compensation term of eq. 11.65 is dropped in the default law, as the book suggests for a lightweight arm (p. 444).

## Laws

Plant `m x'' = u + f_ext`. The desired virtual mass, damping and stiffness are `M_d`, `B_d`, `K_d`; the references are `x_d`, `x_d'`,
`x_d''`.

The impedance law without shaping (the default):

    u = M_d x_d'' - B_d (x' - x_d') - K_d (x - x_d)

It gives `M_d (x'' - x_d'') + B_d (x' - x_d') + K_d (x - x_d) = f_ext` when `m = M_d`. Otherwise the residual is `(m - M_d) x''`.

With `InertiaShaping(m)` the law takes the measured acceleration and is exact for any `m` (eq. 11.65 with the reference term):

    u = (m - M_d) x'' + M_d x_d'' - B_d (x' - x_d') - K_d (x - x_d)

The admittance (position out) is the exact zero-order-hold update of `M x'' + B x' + K x = f_ext`, for a force held over each sample of
length `h`. Its derivation (derived in this track, not cited):

1. Let `p = B / M`, `q = K / M`, `sigma = p / 2`, and let `y(t)` be the solution of `y'' + p y' + q y = 0` with `y(0) = 0`, `y'(0) = 1`.
   With `u = h^2 (q - p^2 / 4)` and `S(u) = sin(z) / z`, `C(u) = cos(z)` for `z^2 = u` (the hyperbolic functions for `u < 0`, the series
   for `|u| <= 1`), `y(h) = a = e^(-sigma h) h S(u)` and `y'(h) = b = e^(-sigma h) (C(u) - sigma h S(u))`.
2. The solution with `x(0) = x0`, `x'(0) = v0` and the constant force `f` is `x(t) = f/K + (x0 - f/K) h0(t) + v0 y(t)` with
   `h0 = y' + p y`. Its derivative is `x' = (x0 - f/K) h0' + v0 y'` with `h0' = -q y`.
3. At `t = h`: `x1 = (b + p a) x0 + a v0 + (1 - b - p a) f / K` and `v1 = -q a x0 + b v0 + q a f / K`.

The block stores the six coefficients of this update. They are computed at compile time for the builder's constants, and at run time
by the same closed form when `SetStiffness` changes the stiffness (one evaluation of the series and of `exp`, a few dozen operations).

The response is exact for a force held over each sample, so the only error is the rounding of the coefficients. The coefficients use
`ConstexprMath::Exponential` (relative error about 1e-14).

## Builder

Required: `Impedance()` or `Admittance()` (exclusive), `Axis()`, `Mass`, `Damping` and `Stiffness`.

- `Mass(M_d)` (kg), positive. `Damping(B_d)` (N s/m), not negative. `Stiffness(K_d)` (N/m), positive, and it can be changed by `SetStiffness`.
- `Saturation(limit)` (N), positive: the impedance output is clamped to plus and minus the limit. Impedance only.
- `InertiaShaping(m)` (kg), positive: the plant's mass of the shaped law. Impedance only.
- `Period(h)` (s), positive: the sample period of the admittance. Required for `Admittance()`, refused for `Impedance()`.

## Public members

Impedance, one axis:

- `Force(referencePosition, referenceVelocity, referenceAcceleration, position, velocity)`: the unshaped law. It is refused at compile time
  with `InertiaShaping`.
- `ForceShaped(..., measuredAcceleration)`: the shaped law. It needs `InertiaShaping`.
- `SetStiffness(value)`: `ResultStatus::invalidParameter` for a value that is not positive; the previous stiffness is kept.
- `SetSaturation(value)`: the same refusal; present only with `Saturation`.

Admittance:

- `Step(externalForce)`: one sample with the force held over it; returns the reference position after the sample.
- `Reset()`: the reference back to rest at the origin.
- `SetStiffness(value)`: as above, and the coefficients are recomputed.

Examples. The owner's configuration, and the force of the impedance law:

```cpp
#include <Utilities/Math/Robotics/Control/Impedance.h>


using Compliance = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Axis()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f);
}>;


Compliance control;
ResultStatus status = control.SetStiffness(300.0f);
float force = control.Force(1.0f, 0.0f, 0.0f, 0.5f, 0.2f);   // -40 * 0.2 - 300 * (0.5 - 1.0) = -8 + 150 = 142
```

The largest form with the force limit and the inertia shaping:

```cpp
#include <Utilities/Math/Robotics/Control/Impedance.h>


using CompliantLimited = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<float>()
		.Impedance()
		.Axis()
		.Mass(2.0f)
		.Damping(40.0f)
		.Stiffness(400.0f)
		.Saturation(30.0f)
		.InertiaShaping(3.0f);
}>;


CompliantLimited shaped;
float limited = shaped.ForceShaped(1.0f, 0.0f, 0.0f, 0.5f, 0.2f, 1.5f);   // clamped to plus and minus 30 N
```

The admittance:

```cpp
#include <Utilities/Math/Robotics/Control/Impedance.h>


using Yielding = Robotics::Impedance<+[] {
	return Robotics::ImpedanceBuilder<double>()
		.Admittance()
		.Axis()
		.Mass(2.0)
		.Damping(40.0)
		.Stiffness(400.0)
		.Period(0.001);
}>;


Yielding admittance;
double reference = admittance.Step(10.0);   // the position reference after 1 ms

void Restart(Yielding& yielding) {
	yielding.Reset();                       // back to rest at the origin
}
```

## Tests

`TestImpedance.cpp` checks the law at numbers worked by hand (192 N from position 0.5 against 1.0 and velocity 0.2, and the reference
terms), the shaping difference, the saturation and its refusal, the refusal of a stiffness that is not positive, the closed loop of the
owner's values against the closed form `x(t) = 0.025 (1 - e^(-10 t) (cos 10 t + sin 10 t))` (bound 1e-7 m, from the RK4 bound at 1 ms),
the shaped closed loop with a plant of mass 3, the admittance step responses (underdamped, overdamped `M = 1, B = 6, K = 5`, critical
`M = 1, B = 4, K = 4`) against their closed forms (bound 1e-9), and the run-time stiffness against the builder's stiffness.

Compile-fail snippets in `BuilderErrors/` cover the builder rules.

## Size

The size probes are `size/m4_impedance_smallest.cpp`, `size/m4_impedance_largest.cpp`, `size/m4_admittance.cpp` and their `m0_` forms (float,
`-Os`). The rows of the robotics size test give the text and RAM each adds over the baseline.
