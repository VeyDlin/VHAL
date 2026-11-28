# RateLimiter

`Common/Utilities/Math/Motion/RateLimiter.h`: a slew-rate limiter. It moves a value toward a target by at most a slope times the period in one step, with a separate slope for a rising and for a falling target. The step is `MoveToward` in `RateKernel.h`, the same function that `RampController::Ramper` in the field oriented control calls.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>
```

Equation, the definition of the limiter (`R` the rising slope, `F` the falling slope, both in units per second):

```
y[k+1] = y[k] + clamp(u[k] - y[k], -F dt, +R dt)
```

With `R = F` this is the symmetric slew of `RampController::Ramper` with `rampDelta = R dt`.

---

## Configuration

A limiter is configured by a captureless lambda that returns a `RateLimiterBuilder`. The number type is written once, in the builder. The builder accepts its calls in any order.

| Builder member | Does |
|---|---|
| `RateLimiterBuilder<T>()` | An empty configuration. `T` is `RealType`: `float`, `double` or `IQ<Q>` |
| `Symmetric(slope)` | The same slope in both directions |
| `Rising(slope)` | The slope of a rising target, with `Falling` |
| `Falling(slope)` | The slope of a falling target, with `Rising` |
| `Period(seconds)` | The fixed period of `Step(target)`. Without it, `Step` takes the period as an argument |

A configuration needs `Symmetric`, or both `Rising` and `Falling`. `Symmetric` cannot be combined with `Rising` or `Falling`. A slope cannot be negative, and a period must be positive. The message of a broken configuration names the limiter.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


// Rising at 2 units per second and falling at 4, one step per millisecond.
using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f).Period(0.001f);
}>;




void Use() {
	Limit limit;
}
```

The forms of the limiter:

| Builder | `Step` | Setters | Storage |
|---|---|---|---|
| `Symmetric(s)` | `Step(target, period)` | `SetSymmetric` | one slope |
| `Symmetric(s).Period(p)` | `Step(target)` | `SetSymmetric` | one slope, no period argument |
| `Rising(r).Falling(f)` | `Step(target, period)` | `SetRising`, `SetFalling` | two slopes |
| `Rising(r).Falling(f).Period(p)` | `Step(target)` | `SetRising`, `SetFalling` | two slopes, no period argument |

A setter of another form is not declared: a call to `SetRising` on a symmetric limiter does not compile.

---

## Use

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;




void Use() {
	Limit limit;
	limit.Reset(0.0f);
	limit.Step(1.0f, 0.1f);
	// Get() is 0.2: the slope 2.0 times the period 0.1.
}
```

A target within one step is reached in that step, and the limiter then holds the target.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;




void Use() {
	Limit limit;
	limit.Reset(0.0f);
	limit.Step(0.1f, 0.1f);
	// Get() is 0.1: the target is inside one step of 0.2, so the limiter reaches it.
}
```

A fixed period is the builder's, and the call takes the target only. A call with the target alone on a configuration without `Period` does not compile.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f).Period(0.1f);
}>;




void Use() {
	Limit limit;
	limit.Reset(0.0f);
	limit.Step(10.0f);
	// Get() is 0.2: the rising slope 2.0 times the period 0.1.
}
```

---

## Methods

| Member | Does |
|---|---|
| `Get()` | The value |
| `Reset(value)` | Sets the value without a step |
| `Step(target)` | One step toward the target, with the builder's period. Exists when the builder has a `Period` |
| `Step(target, period)` | One step toward the target over `period` seconds. Exists when the builder has no `Period`. A negative `period` counts as zero, so the value does not move |
| `SetSymmetric(slope)` | Sets the slope of a symmetric limiter. Exists for `Symmetric` only |
| `SetRising(slope)` | Sets the rising slope. Exists for `Rising` and `Falling` only |
| `SetFalling(slope)` | Sets the falling slope. Exists for `Rising` and `Falling` only |

The slope setters take effect at the next step. The value after a step is never more than the slope times the period away from the value before it.

---

## Number types

`T` is `float`, `double` or `IQ<Q>`. For an IQ, the period and the slope are IQ values: a period of 0.001 s is written `IQ<16>::FromFloat(0.001f)`, and the product `slope * period` rounds to the nearest raw value of `T`. The limiter's step has an error of up to half a raw value per step in `T`.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>
#include <Utilities/Math/IQMath/IQ.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<IQ<16>>().Symmetric(IQ<16>(2.0f));
}>;




void Use() {
	Limit limit;
	limit.Reset(IQ<16>::FromFloat(0.0f));
	limit.Step(IQ<16>::FromFloat(1.0f), IQ<16>::FromFloat(0.125f));
	// Get() is 0.25: the slope times the period is exact in IQ<16>.
}
```

---

---

## Cost

The linked cost of each configuration, in bytes, from `SizeProfiles.cmake`: the image minus the baseline image. Cortex-M4 has the hard-float ABI and `-Os`; the Cortex-M0+ row is the IQ<16> limiter.

| Row | Text | RAM |
|---|---|---|
| `m4_rate_symmetric_fixed`: `Symmetric`, `Period`, `Step(target)` | 40 | 0 |
| `m4_rate_symmetric_dt`: `Symmetric`, `Step(target, period)`, `SetSymmetric` | 60 | 0 |
| `m4_rate_asymmetric_dt`: `Rising`, `Falling`, `Step(target, period)`, both setters | 68 | 0 |
| `m0_iq_rate_symmetric_dt`: `IQ<16>`, `Symmetric`, `Step(target, period)` | 72 | 0 |

A symmetric limiter keeps one slope field and an asymmetric one two. A limiter with a builder `Period` has no period argument.

---

## Members, each in a compiled example

The builder members and the limiter members, in one block for each form. Each block compiles with the module's wiki check.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


void Builders() {
	auto symmetric = Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
	auto asymmetric = Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f);
	auto periodic = Motion::RateLimiterBuilder<float>().Period(0.001f).Symmetric(2.0f);
	static_cast<void>(symmetric);
	static_cast<void>(asymmetric);
	static_cast<void>(periodic);
}
```

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;


void Members() {
	Limit limit;
	limit.Reset(0.0f);
	limit.SetSymmetric(3.0f);
	limit.Step(1.0f, 0.1f);
	float value = limit.Get();
	static_cast<void>(value);
}
```

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f).Period(0.1f);
}>;


void Members() {
	Limit limit;
	limit.Reset(0.0f);
	limit.SetRising(3.0f);
	limit.SetFalling(5.0f);
	limit.Step(1.0f);
	float value = limit.Get();
	static_cast<void>(value);
}
```

The builder reports its configuration with `HasSymmetric()`, `HasRising()`, `HasFalling()`, `HasPeriod()`, `SymmetricSlope()`, `RisingSlope()`, `FallingSlope()` and `PeriodValue()`, all `constexpr`.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


constexpr Motion::RateLimiterBuilder<float> Configured = Motion::RateLimiterBuilder<float>().Rising(2.0f).Falling(4.0f).Period(0.1f);


static_assert(Configured.HasRising());
static_assert(Configured.HasFalling());
static_assert(Configured.HasPeriod());
static_assert(!Configured.HasSymmetric());
static_assert(Configured.RisingSlope() == 2.0f);
static_assert(Configured.FallingSlope() == 4.0f);
static_assert(Configured.PeriodValue() == 0.1f);
```
