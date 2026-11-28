# Motion

`Common/Utilities/Math/Motion`: blocks that shape a setpoint before a controller sees it. Each block is a value type that is stepped
once per tick, and each is selected by a builder, so a block that is not configured has no code in the image.

| Block | Page | Does |
|---|---|---|
| `RateLimiter` | [RateLimiter](RateLimiter.md) | Moves a value toward a target by at most a slope times the period in one step, with a rising and a falling slope |
| `TrapezoidalProfile` | [TrapezoidalProfile](TrapezoidalProfile.md) | A rest-to-rest move with a velocity and an acceleration limit: accelerate, cruise, decelerate |
| `SCurveProfile` | [SCurveProfile](SCurveProfile.md) | A rest-to-rest move with a jerk limit as well: seven segments, with the reduced cases |

The configuration is a captureless lambda that returns a builder. The number type is `RealType`: `float`, `double` or `IQ<Q>`.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;


Limit limit;
```
