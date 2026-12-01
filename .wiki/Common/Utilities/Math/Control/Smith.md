# Smith

Dead-time compensation around a PID controller. A nominal model of the plant without the delay runs beside the plant, and the PID acts
on the predicted output: the model output, corrected by the measured error against the model output from the plant's delay ago. The
configuration is built with `SmithBuilder<T>`, and the controller is a `PID::Controller`, the first template argument of the predictor.

```cpp
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>
```

## Model and equations

The control period is one unit of time, and every quantity is per tick `k`. `y(k)` is the measurement, `ym(k)` the nominal model's
output, and `ymd(k)` the model output `nominalDelay` periods earlier. The predictor computes:

```
yp(k)  = ym(k) + (y(k) - ymd(k))     the feedback of the PID
u(k)   = PID(r(k), yp(k))            the command, the PID's output
ym(k+1) from u(k)                    the model advanced with the command
push ym(k) into the delay line
```

The nominal model is `Gm = K / (tau s + 1)`, with `tau` in periods, optionally in series with an integrator `1 / s`. Both are
discretized with the trapezoid of one period, the bilinear transform `s = 2 (z - 1) / (z + 1)`:

- first order: `b0 = b1 = K / (1 + 2 tau)`, `a1 = (1 - 2 tau) / (1 + 2 tau)`;
- integrator: `b0 = b1 = 1/2`, `a1 = -1`.

The model is applied in the order integrator, then first order. The model output of a tick is the output after the command of the
tick before, so the model has one period of its own: the nominal delay is counted in periods from that output.

When the plant is the model with its output delayed by `d` periods, and the nominal delay is `d`, `y(k) = ymd(k)`, so `yp(k) = ym(k)`:
the PID sees the undelayed model output. The predictor's own tests check this bit for bit.

The nominal model is compile-time only. Its gain, time constant, integrator and buffer size are builder values, read at compile time,
and no run-time setter changes them: there is no `SetModel`. Only the nominal delay has a run-time setter (`SetNominalDelay`). A
run-time model would need its own issue.

Sources: the structure above is derived on this page from the predictor's definition; the original paper on the Smith predictor was not
read, and no equation here is taken from it. The bilinear identity is the one stated above, for one period.

## Number types and bounds

The block is floating point only: `SmithBuilder<T>` takes `float` or `double`, and any other type is refused at compile time. A
fixed-point (IQ) form is not built. The feedback `yp(k) = ym(k) + (y(k) - ymd(k))` depends on the measurement, which has no declared
range, and `Resolve` has no refusal path for an intermediate that leaves the range, so a fixed-point sum could saturate without a report.
A measurement range and a status for the block would add an interface that no configuration in this set asks for.

The builder refuses a time constant below half a period. The model's pole is `a = (2 tau - 1) / (2 tau + 1)` in the sign of the
difference equation `y(k) = b0 (x(k) + x(k-1)) + a y(k-1)`, and the sum of the absolute impulse response of the first-order section is
`K / (2 tau)`. At `tau >= 1/2` that sum is at most `K`, so the model output is bounded by `|K| max|u|` over the command's range; below
half a period the pole is negative, the model rings, and the sum grows past `K`. The refusal is `Smith: FirstOrder needs a time constant
of at least half a period`, and `TestSmith` builds the predictor at exactly half a period.

## Configurations

The smallest is a first-order model with a delay of four periods, and a proportional controller:

```cpp
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>

using Smallest = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.NominalDelay(4);
}>;
```

The largest adds the integrator in series with the model, a proportional-integral controller, and the run-time delay setter (which the
smallest also has):

```cpp
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>

using Largest = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.5f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.Integrator()
		.NominalDelay(4);
}>;
```

## Modules

| Module | Meaning | Rule |
| --- | --- | --- |
| `MaxDelay(steps)` | the buffer of the delay line, in periods; the largest nominal delay | required; at least one |
| `FirstOrder(gain, timeConstant)` | the model `K / (tau s + 1)`, with `tau` in periods | required; gain positive; time constant at least half a period |
| `Integrator()` | the integrator `1 / s` in series with the model | needs `FirstOrder` |
| `NominalDelay(steps)` | the delay at the start, in periods | required; from one to `MaxDelay` |

The errors, at the builder or the predictor, are the messages of the checks: `Smith: choose a nominal model: FirstOrder(gain,
timeConstant)`, `Smith: Integrator needs FirstOrder`, `Smith: NominalDelay needs 1 to MaxDelay steps`, and `Smith: FirstOrder needs a
positive gain and time constant`. The `MaxDelay` buffer is the delay line's capacity, so no memory is allocated at run time.

## Use

Once per tick, the reference is set when it changes, and `Resolve` takes the measurement and returns the command:

```cpp
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>

using Loop = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.5f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.Integrator()
		.NominalDelay(4);
}>;

float Tick(Loop& smith, float reference, float measurement) {
	smith.SetReference(reference);
	return smith.Resolve(measurement);
}
```

`SetNominalDelay(steps)` moves the nominal delay at run time, and returns the status: `invalidParameter` for zero, `outOfRange` above
`MaxDelay`. A refused value leaves the delay as it was.

```cpp
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>

using Loop = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.NominalDelay(4);
}>;

ResultStatus Retune(Loop& smith, std::size_t steps) {
	return smith.SetNominalDelay(steps);
}
```

## Accuracy

The checks compare the predictor with a PID on the undelayed model, driven by the same command, and they are exact: with the delay
matched, the predictor's feedback equals the model output bit for bit, and the two PIDs run the same arithmetic. The integrator and the
first-order section are the same section type with the same coefficients as the reference. A run-time delay set to the plant's delay
gives the undelayed loop from that tick on; before it, the predictor's feedback has the mismatch and is not compared.

## Size

The cost of the predictor on top of the PID alone with the same controller, at `-Os`, in bytes (the size probes of `.test/size`):

| Case | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Smallest: first order, a delay of four periods, proportional (float) | 176 | 96 | 208 | 96 |
| Typical: first order, a delay of four periods, proportional-integral (float) | 188 | 96 | 220 | 96 |
| Largest: integrator, run-time delay setter, proportional-integral (float) | 264 | 112 | 328 | 112 |

The RAM includes the delay line (`MaxDelay` floats: 64 bytes for float at 16 periods) and the state of the sections and the PID. The IQ
form is not built (see Number types and bounds).
