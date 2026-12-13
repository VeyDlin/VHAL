# Motion

`Common/Utilities/Math/Motion`: blocks that shape a setpoint before a controller sees it. Each block is a value type that is stepped
once per tick, and each is selected by a builder, so a block that is not configured has no code in the image.

| Block | Page | Does |
|---|---|---|
| `RateLimiter` | [RateLimiter](RateLimiter.md) | Moves a value toward a target by at most a slope times the period in one step, with a rising and a falling slope |
| `TrapezoidalProfile` | [TrapezoidalProfile](TrapezoidalProfile.md) | A rest-to-rest move with a velocity and an acceleration limit: accelerate, cruise, decelerate |
| `SCurveProfile` | [SCurveProfile](SCurveProfile.md) | A rest-to-rest move with a jerk limit as well: seven segments, with the reduced cases |
| `OnlineTrajectory` | [OnlineTrajectory](OnlineTrajectory.md) | A third-order trajectory whose target may change at any tick: brake, then move; not time-optimal |
| `Profile` | [Profile](Profile.md) | Selects the profile of a builder: the trapezoid, the S-curve or the online trajectory |

The configuration is a captureless lambda that returns a builder. The number type is `RealType`: `float`, `double` or `IQ<Q>`. The size of each configuration is measured by `SizeProfiles.cmake` and given on its page.

```cpp
#include <Utilities/Math/Motion/RateLimiter.h>


using Limit = Motion::RateLimiter<+[] {
	return Motion::RateLimiterBuilder<float>().Symmetric(2.0f);
}>;


Limit limit;
```
