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
	float theta = anglePll.Angle();    // turns, in [0, 1)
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
	anglePllFf.Reset(0.0f, 0.0f);                          // any finite angle, wrapped to [0, 1) by its whole-turn part, and the speed; a NaN or infinity is refused
	anglePllFf.Update(0.25f);                              // one tick, with the measured angle in [0, 1) turns
	float angle = anglePllFf.Angle();                      // the angle in [0, 1) turns
	float speed = anglePllFf.Speed();                      // the speed in turns per second
	float error = anglePllFf.Error();                      // the error of the last tick, in [-1/2, 1/2] turns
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

`Reset(angle, speed)` sets the estimated angle and speed and clears the error. Any finite angle is wrapped into `[0, 1)` by its whole-turn
part, so an angle of 2.5 turns is kept as 0.5. A NaN or infinite angle or speed is refused with `outOfRange`, and the old state stays.

## Helpers

```cpp
#include <Utilities/Math/Estimation/Pll/Pll.h>

// The stability rule of the error recurrence, with c = wn Ts: the loop at 50 Hz and 10 kHz is stable, the loop at 3 kHz is not.
static_assert(Estimation::PllLoopStable(0.0314159f, 0.707f));
static_assert(!Estimation::PllLoopStable(1.885f, 0.707f));

// The difference of two angles in turns, reduced to [-1/2, 1/2]: the short way round the cycle.
static_assert(Turns::WrapTurns(0.7f) < -0.29f && Turns::WrapTurns(0.7f) > -0.31f);

// The wrap of an angle into [0, 1): one turn is added or removed from a value in [-1, 2).
static_assert(Turns::WrapUnit(1.25f) > 0.24f && Turns::WrapUnit(1.25f) < 0.26f);
```

## Equations

The loop is the normalized second-order loop. With the error `e = theta_measured - theta_hat`, reduced to `[-1/2, 1/2]` turns, the
estimates follow

```text
theta_hat' = omega_hat + 2 zeta wn e
omega_hat' = wn^2 e + a_ff
```

where `wn = 2 pi fn` is the natural frequency in rad/s, `zeta` the damping ratio, and `a_ff` the acceleration input (zero without
`Feedforward()`). The discrete form is the explicit Euler step, with `Ts = 1 / rate`, taken with the speed before the update:

```text
e_k       = wrap(z_k - theta_k)                 z_k in [0, 1), wrap to [-1/2, 1/2]
theta_k+1 = wrap01(theta_k + Ts (omega_k + 2 zeta wn e_k))
omega_k+1 = omega_k + Ts (wn^2 e_k + a_ff)
```

`wrap01` is `Turns::WrapUnit`: it removes or adds one turn, so the angle stays in `[0, 1)`. The float resolution is then the same at
every tick, whatever the number of turns the rotor has turned.

### Stability (derived here)

Without the input and the wrap, with `c = wn Ts`, the recurrence of `(theta, omega)` is

```text
theta_k+1 = (1 - 2 zeta c) theta_k + Ts omega_k
omega_k+1 = omega_k - Ts wn^2 theta_k
```

Its characteristic polynomial is `p(lambda) = lambda^2 + a1 lambda + a0` with `a1 = -(2 - 2 zeta c)` and `a0 = 1 - 2 zeta c + c^2`.
The Jury conditions for a second-order real polynomial are `p(1) > 0`, `p(-1) > 0` and `|a0| < 1`. Each one reduces to a polynomial in `c`:

```text
p(1)  = 1 + a1 + a0 = c^2                    > 0      for c > 0
p(-1) = 1 - a1 + a0 = c^2 - 4 zeta c + 4     > 0
a0 < 1   <=>  c^2 - 2 zeta c < 0             <=>  c < 2 zeta
a0 > -1  <=>  c^2 - 2 zeta c + 2 > 0
```

The loop is stable exactly when `c < 2 zeta`, `c^2 - 4 zeta c + 4 > 0` and `c^2 - 2 zeta c + 2 > 0`. For `zeta = 0.707` the first
condition is `wn Ts < 1.414`, which is the rule that `Bandwidth` and `SetBandwidth` apply. An undamped loop is never stable with the
Euler step.

### Steady error of a ramp (derived here)

Let the measured angle have a constant acceleration `a`, so `z_k = a (k Ts)^2 / 2` up to its fraction. In steady state the error is
constant, so the error increment is zero and the speed grows by `a Ts` per tick. The speed update gives
`omega_k+1 - omega_k = Ts (wn^2 e + a_ff)`, which must equal `a Ts`. Without the feedforward the steady error is therefore `e = a / wn^2`
turns exactly, for this discrete scheme, and the steady speed is `a (k Ts + Ts / 2) - 2 zeta wn e`. With `a_ff = a` the steady error is zero.
The transient decays with the poles of `p`, whose modulus is `sqrt(a0)`.

### Step per tick

A tick moves the estimate by `Ts (omega + 2 zeta wn e)`. With `|e| <= 1/2` the move is below one turn when `|omega| < (1 - zeta c) rate`,
so one wrap of the angle is enough: the angle after the move is in `(-1, 2)`. The condition is on the speed the loop follows, in turns per
second. A 50 Hz loop at 10 kHz follows speeds of about 9780 turns/s and below.

### Acquisition

The loop pulls in a speed offset of about its natural frequency. The test starts a 50 Hz loop with a 1000 turns/s offset and the estimate
cycle-slips: it does not settle. Start the estimate on the speed of the measured angle when that speed is known (`Reset`).

### Not in this block

A count of whole turns is not kept. Each tick the angle wraps, so a rotor that turns 10^6 times keeps the same float resolution. A
whole-turn counter is a possible separate module, with its own range rule, if a consumer needs the unwrapped angle.

The number type is `float` or `double`. Units are turns, turns per second and turns per second squared, and the natural frequency is
given in hertz to the builder. The internal rates are in rad/s.
