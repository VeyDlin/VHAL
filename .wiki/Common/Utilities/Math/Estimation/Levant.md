# Levant

Levant's robust exact differentiator: the derivative of a signal, estimated from the signal alone, once per tick. The header is
`Utilities/Math/Estimation/Differentiator/Levant.h`. This page documents the first order. The second order (Levant 2003, Section 7)
is not built yet.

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

## Builder

| Step | Meaning | Rule |
|------|---------|------|
| `Order1(L)` | The first order, with the bound L on the second derivative | Required, above zero |
| `FixedRate(hz)` | The rate of `Update` in hertz; the sampling period is its inverse | Required, above zero |

The builder checks its rules when the differentiator is defined, so a configuration that breaks a rule does not compile. The messages
start with `Levant: `.

## Equations

The continuous form (Levant 1998, Automatica 34(3), eqs. (3) and (4), printed pp. 380 to 381, with the printed gains alpha = 1.1 C and
lambda = C^(1/2); the same form as Levant, Int. J. Control 76(9-10), 2003, eq. (14), at order one, where lambda0 = C^(1/2) is on the power
term and lambda1 = 1.1 C on the sign term). With the error e = z0 - f:

```
z0' = z1 - lambda0 |e|^(1/2) sign(e)
z1' = -lambda1 sign(e)           lambda0 = L^(1/2), lambda1 = 1.1 L
```

The discrete form is the explicit Euler step of these equations at the sampling period. At order one the Taylor terms of the
homogeneous discrete differentiator (Barbot, Levant, Livne, Lunz, Automatica 112, 2020, eqs. (16) and (17)) are empty, so the Euler step
is that form. The optional correction of its eq. (21) is not used.

The error uses the state held before the step, so the estimate returned after the sample at time t is the estimate for the next tick,
t + Ts.

## Accuracy

Sampled signal, no noise (Levant 2003, Theorem 7): the estimate of f^(i) has the error tau^(n+1-i). At order one the signal has
tau^2 and the derivative has tau^1. The 1998 paper's Theorem 3 gives tau^2 for the derivative; this page follows the 2003 theorem, which
is the one read clearly. The test checks the exponents of the two orders against these values.

Noisy signal (Levant 1998, Theorem 2): the derivative error is at most b (C^(1/2)) eps^(1/2) after a finite time, with b depending on
the gains and no constant given.

The gains are fixed by L. The 1998 paper's condition alpha > C with lambda^2 >= 4 C (alpha + C) / (alpha - C) is not enforced: the paper
calls it a crude estimate, and its own printed choice does not meet it. The printed pair, with the convergence function Phi = 0.988 < 1
that Theorem 1 requires, is the one used.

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

`SetLipschitz(L)` is refused with `invalidParameter` when L is not above zero or is NaN, and with `outOfRange` when L is infinite or too
large for the type. The old value stays (R1).

## Cost

Cortex-M4 (hard FPU) and Cortex-M0+ (no FPU), at -Os, measured by the size test with the baseline subtracted:

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| First order, float, rate 10 kHz | 152 | 24 | 3884 | 24 |

The M0+ text is the software square root (`SquareRoot.h`), which the M4 does not need. The second order is not measured yet.

## Sources

- Levant, A., "Robust exact differentiation via sliding mode technique", Automatica 34(3), 379 to 384, 1998, eqs. (3), (4), Theorems
  1 and 2, printed pp. 380 to 381 (the scanned copy was read from the rendered page).
- Levant, A., "Higher-order sliding modes, differentiation and output-feedback control", Int. J. Control 76(9-10), 2003, eq. (14),
  Theorem 6 and Theorem 7, printed pp. 931 to 933.
- Barbot, J.-P., Levant, A., Livne, M., Lunz, D., "Discrete differentiators based on sliding modes", Automatica 112, 2020 (accepted
  manuscript 2019), eqs. (7), (13) to (17), Theorem 2.
