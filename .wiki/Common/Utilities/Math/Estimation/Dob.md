# Dob

A disturbance observer for a first-order nominal plant. It returns the estimate of the disturbance, in the units of the input. The
header is `Utilities/Math/Estimation/Disturbance/Dob.h`.

## Smallest configuration

First-order Q filter, with its time constant in seconds.

```cpp
#include <Utilities/Math/Estimation/Disturbance/Dob.h>

using LoadObserver = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>()
		.Nominal(10.0f, 100.0f)
		.QFilter(0.001f)
		.FixedRate(10000);
}>;

LoadObserver loadObserver;

float Tick(float output, float command) {
	return loadObserver.Update(output, command);   // the disturbance estimate
}
```

## Largest configuration

The second-order Q filter: the same time constant, with two first-order stages of the same time constant.

```cpp
#include <Utilities/Math/Estimation/Disturbance/Dob.h>

using LoadObserverSecond = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>()
		.Nominal(10.0f, 100.0f)
		.QFilter(0.001f, 2)
		.FixedRate(10000);
}>;

LoadObserverSecond loadObserverSecond;

float Tick(float output, float command) {
	float dHat = loadObserverSecond.Update(output, command);
	float compensated = command - dHat;   // the caller's compensation
	return compensated;
}
```

## Builder

| Step | Meaning | Rule |
|------|---------|------|
| `Nominal(a, b)` | The nominal model `y' = -a y + b (u + d)`: the output gain `a` and the input gain `b` | Required. The input gain must not be zero |
| `QFilter(tq, order)` | The time constant of the Q filter in seconds, and its order, 1 (default) or 2 | Required. The time constant above zero, at least the sampling period; the order is 1 or 2 |
| `FixedRate(hz)` | The rate of `Update` in hertz; the sampling period is its inverse | Required, above zero |

The builder checks its rules when the observer is defined, so a configuration that breaks a rule does not compile. The messages start
with `DOB: `.

The second-order stage exists only when the order is 2. Without it the observer has no second stage in the image.

## Members

```cpp
#include <Utilities/Math/Estimation/Disturbance/Dob.h>
#include <Utilities/Result/ResultStatus.h>

using LoadObserver = Estimation::Dob<+[] {
	return Estimation::DobBuilder<float>()
		.Nominal(10.0f, 100.0f)
		.QFilter(0.001f)
		.FixedRate(10000);
}>;

LoadObserver loadObserver;

void Use() {
	float dHat = loadObserver.Update(0.0f, 0.0f);            // one tick: the output and the input applied at this tick
	loadObserver.Reset();                                     // clears the filter states and the previous sample
	float a = loadObserver.Gain();                            // the output gain of the nominal model
	float b = loadObserver.InputGain();                       // the input gain of the nominal model
	float tq = loadObserver.TimeConstant();                   // the time constant of the Q filter, seconds
	ResultStatus nominal = loadObserver.SetNominal(12.0f, 90.0f);
	ResultStatus filter = loadObserver.SetQTimeConstant(0.002f);
	(void)dHat;
	(void)a;
	(void)b;
	(void)tq;
	(void)nominal;
	(void)filter;
}
```

`SetNominal(a, b)` and `SetQTimeConstant(tq)` are the run-time settings. A value that is not a number is refused with `outOfRange`. An
input gain of zero is refused with `invalidParameter`, a time constant of zero or less with `invalidParameter`, and a time constant
below the sampling period with `outOfRange`. A refused value keeps the old one.

`Update` returns the estimate of the disturbance of the tick before. The state starts at rest, with a zero output and a zero input.

A tick whose disturbance or command is not a finite number is skipped: an output step too large for the type at this rate, or a NaN or
infinite command. The state and the previous output and command keep their values, and `Update` returns the held estimate, the last
finite one, again. The next accepted tick differences against the last accepted output.

## Method

The nominal model is `y' = -a y + b (u + d)`, where `u` is the input, `y` the output and `d` the disturbance in the units of `u`. The
disturbance observer estimates `d` with the low-pass `Q(s) = g / (s + g)`, where `g = 1 / tq` has unit DC gain:

    d_hat = Q(s) [ (s + a) y / b - u ]

The bracket is the disturbance itself when the plant is the nominal model, since `(y' + a y) / b - u = d`. The derivative is taken from
the samples. With the sampling period `Ts` and the previous output and input stored:

    w_k = ((y_k - y_k-1) / Ts + a y_k-1) / b - u_k-1
    q_k = r q_k-1 + (1 - r) w_k,     r = 1 / (1 + c),   c = Ts / tq

For the Euler step of the nominal model, `w_k` equals the disturbance of the previous tick exactly. The filter is the backward Euler form of
`Q`, so its step response to a unit disturbance is `1 - r^k` at tick `k`. The estimate therefore lags the disturbance by one tick. The
second order filter applies the same stage a second time.

The source of the structure is Sariyildiz and Ohnishi, "A Guide to Design Disturbance Observer based Motion Control Systems",
arXiv:2105.00615 (2021), Section II and Fig. 1(a): the low-pass `Q(s) = g / (s + g)` and the inverse of the nominal model applied to the
output. The guide gives no equation number for the estimate, so the discrete form above is derived from the nominal model. Its reference
list gives the origins of the observer as Ohnishi, Ohnishi and Miyachi, IPEC-Tokyo (1983), pp. 1209-1218, and Ohnishi, Shibata and Murakami,
IEEE/ASME Transactions on Mechatronics 1(1), pp. 56-67 (1996). Those two were not read.

## Closed loop on the rotor

The test runs the observer on `Simulation/Mechanics/Rotor` (`J = 1e-3`, viscous `0.1`) with a `TorqueSource` at zero. The observer's
nominal model is the rotor's own: `a = b / J = 100` and `b = 1 / J = 1000`. The rotor is `J w' = Te - tau - b w`, which is the nominal model
with `u = Te` and `d = -tau`, so the estimate is `-tau`. A load step of `tau = 0.2 N m` at the start of the first period gives `d = -0.2`.

For the sampled output, the observer's input over period `j` is the mean of `d` over the period plus `(a / b)` times the difference of the
output from its period mean. Since the speed moves by at most `Ts` times `b |tau|` in one period, that difference is at most `a Ts |tau|`,
which is `2e-3` here. The filter is a weighted mean of its inputs, so its error is bounded by the same value. The envelope of the estimate
at period `j` is therefore

    |E_j - D (1 - exp(-(j - 1) c))| <= |D| exp(-j c) max(exp(c), exp(j c^2 / 2)) + a Ts |tau|,     c = Ts / tq

The first term is the lag of one tick and the first-order response of the filter. The test checks this envelope in each of the 3000 periods,
and the final estimate equals the load to `1e-9`. A time constant twice the true one leaves the envelope in the first periods.

## Cost per tick

The first order has five multiplies and four adds per tick, the second order two multiplies and one add more. There is no division, no
`exp` and no library call in the tick: the division by `b` and the rate are constants of the configuration, and the coefficients `r`
and `1 - r` are computed when the time constant is set.

## Noise

The difference amplifies the noise of the output by `1 / (Ts b)` before the filter. The bandwidth of the filter is therefore limited by
the noise of the measurement. The source notes the same limit: a disturbance observer needs a precise velocity measurement, and its
bandwidth is set by the noise.
