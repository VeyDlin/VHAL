# Levant

Levant's robust exact differentiator: the derivative of a signal, estimated from the signal alone, once per tick. The header is
`Utilities/Math/Estimation/Differentiator/Levant.h`. The first order estimates the signal and its derivative; the second order also
estimates the second derivative.

## Smallest configuration

First order, with the bound on the second derivative of the signal and the rate.

```cpp
#include <Utilities/Math/Estimation/Differentiator/Levant.h>

using SlopeDiff = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>()
		.Order1(100.0f)
		.FixedRate(10000);
}>;

SlopeDiff slopeDiff;

float Tick(float signal) {
	float rate = slopeDiff.Update(signal);    // the derivative estimate, for the next tick
	return rate;
}
```

`Order1(L)` takes the bound L on the second derivative of the signal, in units of the signal per second squared. The estimate of
the signal is `Signal()`, and the estimate of its derivative is the value `Update` returns, also `Derivative()`.

## Largest configuration

Second order, with the bound on the third derivative of the signal and the rate. The estimate of the second derivative is `Second()`.

```cpp
#include <Utilities/Math/Estimation/Differentiator/Levant.h>

using SlopeDiffSecond = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>()
		.Order2(100.0f)
		.FixedRate(10000);
}>;

SlopeDiffSecond slopeDiffSecond;

float Tick(float signal) {
	float rate = slopeDiffSecond.Update(signal);    // the derivative estimate, for the next tick
	return rate;
}
```

`Order2(L)` takes the bound L on the third derivative of the signal, in units of the signal per cube second.

## Builder

| Step | Meaning | Rule |
|------|---------|------|
| `Order1(L)` or `Order2(L)` | The order, with the bound L on the highest derivative the block uses | Required, above zero |
| `FixedRate(hz)` | The rate of `Update` in hertz; the sampling period is its inverse | Required, above zero |

The builder checks its rules when the differentiator is defined, so a configuration that breaks a rule does not compile. The messages
start with `Levant: `.

## Equations

The continuous form of the first order (Levant 1998, Automatica 34(3), eqs. (3) and (4), printed pp. 380 to 381, with the printed gains
alpha = 1.1 C and lambda = C^(1/2); the same form as Levant, Int. J. Control 76(9-10), 2003, eq. (14), where lambda0 = C^(1/2) is on the
power term and lambda1 = 1.1 C on the sign term). With the error e = z0 - f:

```
z0' = z1 - lambda0 |e|^(1/2) sign(e)
z1' = -lambda1 sign(e)           lambda0 = L^(1/2), lambda1 = 1.1 L
```

The continuous form of the second order (Levant 2003, section 7, printed p. 933, scaled by L with its Proposition 4, printed p. 932):

```
z0' = v0 = z1 - 3 L^(1/3) |e|^(2/3) sign(e)
z1' = v1 = z2 - 1.5 L^(1/2) |z1 - v0|^(1/2) sign(z1 - v0)
z2' = -1.1 L sign(z2 - v1)
```

The discrete form is the explicit Euler step of these equations at the sampling period. At order one the Taylor terms of the homogeneous
discrete differentiator (Barbot, Levant, Livne, Lunz, Automatica 112, 2020, eqs. (16) and (17)) are empty, so the Euler step is that form.
At order two the Taylor term of eq. (17) adds z2 tau^2 / 2 to the signal per tick, and nothing to the derivatives. The optional correction
of its eq. (21) is not used at either order.

The error uses the state held before the step, so the estimate returned after the sample at time t is the estimate for the next tick,
t + Ts.

## Accuracy

Sampled signal, no noise (Levant 2003, Theorem 7): the estimate of f^(i) has the error tau^(n+1-i), where n + 1 is the order of the bound.

| Order | Signal | Derivative | Second derivative |
|---|---|---|---|
| One | tau^2 | tau^1 | not estimated |
| Two | tau^3 | tau^2 | tau^1 |

The 1998 paper's Theorem 3 gives tau^2 for the first-order derivative; this page follows the 2003 theorem, which is the one read clearly.
The theorem's exponents are asymptotic as the step goes to zero. At L = 8 the second order is not yet in that regime at 1 kHz: the
exponents between 1 kHz and 2 kHz are 2.70, 1.79 and 0.84, and between 4 kHz and 8 kHz they are 2.99, 1.97 and 1.00. The test checks the
second order at 4 kHz against 8 kHz, with the sweep from 500 Hz in its comment. The test checks the exponents, not the constants of the
theorem, which the sources do not give.

Noisy signal (Levant 1998, Theorem 2): the first-order derivative error is at most b (C^(1/2)) eps^(1/2) after a finite time, with b
depending on the gains and no constant given.

Float floor of the second order. The power term 3 L^(1/3) |e|^(2/3) has no finite slope at e = 0, so a rounding of the error e by delta
moves the rate by up to 3 L^(1/3) delta^(2/3). The rounding of e is about two ulps of the largest signal magnitude M, so in float the
derivative error has a floor of about 3 L^(1/3) (2 ulp(M))^(2/3). For L = 8 and M = 1 the floor is 2.31e-4, and the float run at 1 kHz
measures 1.47e-4 in the test.

The gains are fixed by L. The 1998 paper's condition alpha > C with lambda^2 >= 4 C (alpha + C) / (alpha - C) is not enforced: the paper
calls it a crude estimate, and its own printed choice does not meet it. The printed pair, with the convergence function Phi = 0.988 < 1
that Theorem 1 requires, is the one used at order one. The order-two gains are the source's and are not checked against a convergence
condition.

## Members

```cpp
#include <Utilities/Math/Estimation/Differentiator/Levant.h>

using SlopeDiff = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>()
		.Order1(100.0f)
		.FixedRate(10000);
}>;

SlopeDiff slopeDiff;

void Use() {
	slopeDiff.Reset(0.0f, 0.0f);                       // the signal and the derivative estimates
	float rate = slopeDiff.Update(0.5f);               // one tick: the signal sample, returns the derivative estimate
	float signal = slopeDiff.Signal();                 // the estimate of the signal
	float derivative = slopeDiff.Derivative();         // the estimate of the derivative
	float bound = slopeDiff.Lipschitz();               // the bound L
	ResultStatus status = slopeDiff.SetLipschitz(200.0f);
	(void)rate;
	(void)signal;
	(void)derivative;
	(void)bound;
	(void)status;
}
```

The second order has the same members, and two more:

```cpp
#include <Utilities/Math/Estimation/Differentiator/Levant.h>

using SlopeDiffSecond = Estimation::Levant<+[] {
	return Estimation::LevantBuilder<float>()
		.Order2(100.0f)
		.FixedRate(10000);
}>;

SlopeDiffSecond slopeDiffSecond;

void Use() {
	slopeDiffSecond.Reset(0.0f, 0.0f, 0.0f);           // the signal, the derivative and the second derivative estimates
	float rate = slopeDiffSecond.Update(0.5f);         // one tick: the signal sample, returns the derivative estimate
	float curvature = slopeDiffSecond.Second();        // the estimate of the second derivative
	float bound = slopeDiffSecond.Lipschitz();         // the bound L
	ResultStatus status = slopeDiffSecond.SetLipschitz(200.0f);
	(void)rate;
	(void)curvature;
	(void)bound;
	(void)status;
}
```

`SetLipschitz(L)` is refused with `invalidParameter` when L is not above zero or is NaN, and with `outOfRange` when L is infinite or too
large for the type. The old value stays (R1). `Second()` is zero at the first order.

## Cost

Cortex-M4 (hard FPU) and Cortex-M0+ (no FPU), at -Os, measured by the size test with the baseline subtracted:

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| First order, float, rate 10 kHz | 152 | 24 | 3884 | 24 |
| Second order, float, rate 10 kHz | 484 | 32 | 5000 | 32 |

The M0+ text is the software square root (`SquareRoot.h`), which the M4 does not need. The second order adds the cube root, `std::cbrt`,
from libm: about 180 bytes of text on Cortex-M4 and no data or bss. The first order has no field for the second derivative.

## Sources

- Levant, A., "Robust exact differentiation via sliding mode technique", Automatica 34(3), 379 to 384, 1998, eqs. (3), (4), Theorems
  1 and 2, printed pp. 380 to 381 (the scanned copy was read from the rendered page).
- Levant, A., "Higher-order sliding modes, differentiation and output-feedback control", Int. J. Control 76(9-10), 2003, eq. (14),
  section 7, Propositions 4, Theorem 6 and Theorem 7, printed pp. 931 to 933.
- Barbot, J.-P., Levant, A., Livne, M., Lunz, D., "Discrete differentiators based on sliding modes", Automatica 112, 2020 (accepted
  manuscript 2019), eqs. (7), (13) to (17), Theorem 2.
