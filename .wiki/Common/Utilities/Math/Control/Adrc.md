# Adrc

Active disturbance rejection control: a linear extended state observer (ESO) estimates the total disturbance of the plant, and a
proportional law (first order) or a proportional-derivative law (second order) acts on the estimate. The configuration is built with
`AdrcBuilder<T>`, and a module that is not chosen has no member, no field and no code.

```cpp
#include <Utilities/Math/Control/Adrc/Adrc.h>
```

## Model and equations

The plant is `y' = f + b0 u` (first order) or `y'' = f + b0 u` (second order), with `f` the total disturbance and `b0` the input gain.
The observer, with the error `e = z1 - y`, is:

- first order: `z1' = z2 + b0 u - beta1 e`, `z2' = -beta2 e`, with `beta1 = 2 wo` and `beta2 = wo^2`;
- second order: `z1' = z2 - beta1 e`, `z2' = z3 + b0 u - beta2 e`, `z3' = -beta3 e`, with `beta1 = 3 wo`, `beta2 = 3 wo^2` and `beta3 = wo^3`.

The gains come from the characteristic polynomial `(s + wo)^n` of the error (`n + 1` for the second-order observer). The control law
places the closed loop at `(s + wc)^n`:

- first order: `u = (kp (v - z1) - z2) / b0` with `kp = wc`;
- second order: `u = (kp (v - z1) - kd z2 - z3) / b0` with `kp = wc^2` and `kd = 2 wc`.

`z1` estimates `y`, `z2` estimates `y'` (second order) or `f` (first order), and `z3` estimates `f` (second order). The derivative of the
reference is taken as zero in this block.

Sources: the observer and the control law are the bandwidth parameterisation of Gao (2003), "Scaling and bandwidth-parameterization based
controller tuning", ACC 2003. The original was not read. The equations are taken from the restatement in arXiv 2305.16705, "From PID to
ADRC and back": its eqs. (12) to (14) give the observer structure, eq. (34) the controller poles and eq. (35) the observer poles, from
which the gains above follow.

## Number types

The block is floating point only: `AdrcBuilder<T>` takes `float` or `double`, and any other type is refused at compile time. A fixed-point
(IQ) form is not built. The observer's states of a high-gain ESO peak during transients well above the output limits and the
measurement, and no static bound from those limits covers the peak. A saturating fixed-point observer would then corrupt the estimate
without a sign of it, so the block has no fixed-point form.

## Configurations

The smallest is a first-order observer with the proportional law, and nothing else:

```cpp
#include <Utilities/Math/Control/Adrc/Adrc.h>

using Smallest = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;
```

The typical configuration is a second-order observer with output limits and an output rate limit:

```cpp
#include <Utilities/Math/Control/Adrc/Adrc.h>

using Typical = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 100.0f)
		.OutputLimits(-1.0f, 1.0f)
		.OutputRateLimit(2.0f)
		.FixedRate(1000);
}>;
```

The largest configuration adds the disturbance clamp, so the second-order block has every module except the tracking differentiator,
which is deferred to issue #97.

```cpp
#include <Utilities/Math/Control/Adrc/Adrc.h>

using Largest = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 100.0f)
		.OutputLimits(-1.0f, 1.0f)
		.OutputRateLimit(2.0f)
		.DisturbanceClamp(5.0f)
		.FixedRate(1000);
}>;
```

## Modules

| Module | Meaning | Rule |
| --- | --- | --- |
| `FirstOrder()` / `SecondOrder()` | the observer order | exactly one: `ADRC: choose FirstOrder or SecondOrder` |
| `InputGain(b0)` | the input gain of the plant | required; not zero (`ADRC: InputGain must not be zero`) |
| `Bandwidths(wc, wo)` | the control and observer bandwidths, in 1/s | required; both finite and positive; given once |
| `FixedRate(hz)` | the tick rate | required; positive; given once; the period is `1 / hz` |
| `OutputLimits(min, max)` | the applied input is held in `[min, max]` | `min` not above `max`, both fit the number type |
| `OutputRateLimit(rate)` | the applied input moves at most `rate` per second | `rate` positive |
| `DisturbanceClamp(limit)` | the disturbance estimate (`z3`, or `z2` first order) is held in `[-limit, limit]` | `limit` positive |

The tracking differentiator of the reference is not part of this block yet, so the reference is used as given.

## Use

Once per tick, `Resolve` takes the measurement and returns the applied input. The reference is set when it changes:

```cpp
#include <Utilities/Math/Control/Adrc/Adrc.h>

using Loop = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;

float Tick(Loop& loop, float setpoint, float measurement) {
	loop.SetReference(setpoint);
	return loop.Resolve(measurement);
}
```

Each tick, `Resolve` forms the command from the estimates the tick starts with. The output limits and the rate limit give the applied input,
which is returned. The observer then steps with the applied input and the measurement, and the disturbance clamp bounds the disturbance
estimate. With no limits the applied input is the command.

## Members

Each public member, with its own example:

```cpp
#include <Utilities/Math/Control/Adrc/Adrc.h>

using Full = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 100.0f)
		.OutputLimits(-1.0f, 1.0f)
		.OutputRateLimit(2.0f)
		.DisturbanceClamp(5.0f)
		.FixedRate(1000);
}>;

void Members(Full& loop) {
	loop.SetReference(0.5f);                              // the reference of the next ticks
	ResultStatus limits = loop.SetOutputLimits(-0.5f, 0.5f);   // a minimum above the maximum, or a NaN, is invalidParameter
	ResultStatus rate = loop.SetRateLimit(4.0f);          // a rate that is not positive is invalidParameter
	ResultStatus clamp = loop.SetDisturbanceLimit(2.0f);  // a negative limit is invalidParameter
	float applied = loop.Resolve(0.0f);                   // one tick; returns the applied input
	float disturbance = loop.Disturbance();               // z3 (second order) or z2 (first order)
	(void)limits;
	(void)rate;
	(void)clamp;
	(void)applied;
	(void)disturbance;
}
```

`SetReference`, `SetControlBandwidth` (wc), `SetObserverBandwidth` (wo) and `SetInputGain` (b0) are declared for every block. The setters
`SetOutputLimits`, `SetRateLimit` and `SetDisturbanceLimit` are declared only with their modules: `OutputLimits`, `OutputRateLimit` and
`DisturbanceClamp`. `Reset` clears the observer state and the rate state, and keeps the reference, the gains, the limits and the clamp.

A refused value returns `ResultStatus` and keeps the old value: `outOfRange` for a value that does not fit the number type,
`invalidParameter` for a NaN, an infinity, an inverted pair of limits, a rate or clamp that is not positive, a bandwidth that is not
positive, a zero input gain, or an observer bandwidth with `wo h` at 2 or more. The last bound is the stability of the observer's forward
Euler step: its error has the eigenvalue `1 - h wo`, which is inside the unit circle only for `h wo` below 2. The builder states the same
bound at compile time, so `Bandwidths(20, 3000)` at 1 kHz is refused.

## Accuracy

The checks are in `TestAdrc`, on float and double. The observer's error decays as `exp(-wo t)`. A second-order closed loop with a
constant disturbance of 2 runs for 4 s at wc = 5, the smallest whole number of seconds at which the transient `(1 + wc t) exp(-wc t)` is
below 1e-6, and the output reaches the reference and `Disturbance` reaches the disturbance within 1e-3 (float) and 1e-6 (double). The
Euler truncation of the plant and the observer at 1 kHz is the stated limit of these tolerances; it is an estimate, not a derived bound.

The output limit holds exactly: the first applied input of a saturated loop is the upper limit, and every applied input is inside the
limits. The rate limit moves the applied input by `rate / 1000` per tick, which is exact in the arithmetic of five ticks (within 1e-6 for
float). The disturbance clamp holds the estimate inside its limit at every tick, and its largest value is the limit, because the unclamped
estimate of the same loop passes the limit at some tick.

## Size

The cost is the block's own code and state, measured against the baseline of the same loop with the block replaced by the identity
(`Control/Adrc/.test/size/Size.cmake`). The M4 rows are on the hard-float Cortex-M4 and the M0+ rows on the soft-float Cortex-M0+, at -Os.

| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| First order, float, the proportional law and the observer (smallest) | 104 | 32 | 2452 | 32 |
| Second order, float, output limits and output rate limit (typical) | 232 | 60 | 3172 | 60 |
| Second order, float, output limits, rate limit and disturbance clamp (largest configuration) | 268 | 64 | 3216 | 64 |

The RAM is the observer state, the reference and the configured values (the gains, the input gain b0 and its reciprocal, and the limits,
the rate and the clamp, each present only when its module is chosen).

The law multiplies by the stored reciprocal of b0, so a tick never divides. The observer multiplies by b0 itself, so the smallest row has
two products by the stored gains: the cost of those products and the loads they need is the difference from a block whose gains fold to
constants.
