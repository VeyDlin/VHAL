# Pll

A second-order phase-locked loop: the angle and the speed of a measured angle, in turns and turns per second. The header is
`Utilities/Math/Estimation/Pll/Pll.h`.

## Smallest configuration

Second order, with the natural frequency and the damping. No feedforward.

```cpp
#include <Utilities/Math/Estimation/Pll/Pll.h>

using AnglePll = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>()
		.Bandwidth(50.0f, 0.707f)
		.FixedRate(10000);
}>;

AnglePll anglePll;

void Tick(float encoderTurns) {
	anglePll.Update(encoderTurns);
	float theta = anglePll.Angle();    // turns, unwrapped
	float speed = anglePll.Speed();    // turns per second
	(void)theta;
	(void)speed;
}
```

## Largest configuration

The acceleration feedforward: `Feedforward()` adds the input and its setter. The acceleration is in turns per second squared.

```cpp
#include <Utilities/Math/Estimation/Pll/Pll.h>

using AnglePllFf = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>()
		.Bandwidth(50.0f, 0.707f)
		.FixedRate(10000)
		.Feedforward();
}>;

AnglePllFf anglePllFf;

void Tick(float encoderTurns, float accelerationTurnsPerSec2) {
	anglePllFf.SetFeedforward(accelerationTurnsPerSec2);
	anglePllFf.Update(encoderTurns);
}
```

## Builder

| Step | Meaning | Rule |
|------|---------|------|
| `Bandwidth(hz, zeta)` | The natural frequency in hertz and the damping ratio | Required. The frequency must be above zero, the damping zero or more, and the loop stable at the rate |
| `FixedRate(hz)` | The rate of `Update` in hertz; the sampling period is its inverse | Required, above zero |
| `Feedforward()` | The acceleration input, in turns per second squared | Given once. Declares `SetFeedforward` and `Acceleration` |

A step that is not given has no code and no field in the controller.

The builder checks its rules when the controller is defined, so a configuration that breaks a rule does not compile. The messages
start with `PLL: `.

## Members

```cpp
#include <Utilities/Math/Estimation/Pll/Pll.h>

using AnglePllFf = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>()
		.Bandwidth(50.0f, 0.707f)
		.FixedRate(10000)
		.Feedforward();
}>;

AnglePllFf anglePllFf;

void Use() {
	anglePllFf.Reset(0.0f, 0.0f);                          // the angle and the speed; the error is cleared
	anglePllFf.Update(0.25f);                              // one tick, with the measured angle in turns
	float angle = anglePllFf.Angle();                      // the angle in turns, unwrapped
	float speed = anglePllFf.Speed();                      // the speed in turns per second
	float error = anglePllFf.Error();                      // the error of the last tick, in the half turn
	float naturalRate = anglePllFf.NaturalRate();          // the natural frequency in rad/s
	float damping = anglePllFf.Damping();                  // the damping ratio
	float acceleration = anglePllFf.Acceleration();        // the feedforward input, Feedforward() only
	ResultStatus status = anglePllFf.SetBandwidth(40.0f, 0.707f);
	ResultStatus input = anglePllFf.SetFeedforward(0.0f);  // Feedforward() only
	(void)angle;
	(void)speed;
	(void)error;
	(void)naturalRate;
	(void)damping;
	(void)acceleration;
	(void)status;
	(void)input;
}
```

`SetBandwidth(hz, zeta)` and `SetFeedforward(value)` return a `ResultStatus`. A natural frequency of zero or less, or a negative
damping, is refused with `invalidParameter`. A loop that the rate cannot follow is refused the same way. `SetFeedforward` refuses a
value that is not a number, or that is too large for the number type, with `outOfRange`. A refused value keeps the old one.

## Helpers

```cpp
#include <Utilities/Math/Estimation/Pll/Pll.h>

// The Jury conditions of the error recurrence, with c = wn Ts: the loop at 50 Hz and 10 kHz is stable, the loop at 3 kHz is not.
static_assert(Estimation::PllLoopStable(0.0314159f, 0.707f));
static_assert(!Estimation::PllLoopStable(1.885f, 0.707f));

// The difference reduced to the half turn: every whole turn is removed.
static_assert(Estimation::WrapHalfTurn(2.3f) > 0.29f && Estimation::WrapHalfTurn(2.3f) < 0.31f);
```

## Equations

The loop is the normalized second-order loop (Best, *Phase-Locked Loops: Design, Simulation, and Applications*, 7th ed., McGraw-Hill,
2016, ch. 2). With the error `e = theta_measured - theta_hat`, wrapped to the half turn, the estimates follow

```text
theta_hat' = omega_hat + 2 zeta wn e
omega_hat' = wn^2 e + a_ff
```

where `wn = 2 pi fn` is the natural frequency in rad/s, `zeta` the damping ratio, and `a_ff` the acceleration input (zero without
`Feedforward()`). The error transfer of the loop without the input is `s^2 / (s^2 + 2 zeta wn s + wn^2)`, so a ramp in angle with
constant acceleration `a` leaves the steady error `a / wn^2` turns (the final value theorem on `s E(s)`).

The discrete form is the explicit Euler step, with `Ts = 1 / rate`, taken with the speed before the update:

```text
e_k       = wrap(z_k - theta_k)
theta_k+1 = theta_k + Ts (omega_k + 2 zeta wn e_k)
omega_k+1 = omega_k + Ts (wn^2 e_k + a_ff)
```

The error recurrence has the characteristic polynomial `lambda^2 + a1 lambda + a0` with `c = wn Ts`, `a0 = 1 - 2 zeta c + c^2` and
`a1 = -(2 - 2 zeta c)`. Its Jury conditions are `|a0| < 1` and `|a1| < 1 + a0`. They hold for every damping below one when `c` is below
`2 zeta`, which is the rule of `Bandwidth`. For a ramp the Euler step keeps the steady error at `a / wn^2` exactly: the speed grows by
`a Ts` per tick only when `wn^2 e = a`. With the feedforward `a_ff = a`, the steady error is zero.

The angle is unwrapped: it counts whole turns, so the measured angle may be an encoder fraction in `[0, 1)` and the estimate keeps
counting. The error takes the short way round the cycle, with every whole turn removed. The difference must be below 2^30 turns in
magnitude.

The number type is `float` or `double`. Units are turns, turns per second and turns per second squared, and the natural frequency is
given in hertz to the builder. The internal rates are in rad/s.
