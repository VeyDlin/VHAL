# Apply

Applies the gains of a rule to a `PID::Controller` through its refusing setters. The rules of [Rule](Rule.md) return `Gains`, in the parallel form the controller stores (`Ki = Kp / Ti`, `Kd = Kp Td`). A rule's result is then applied in one call, and the controller keeps all of its old gains when any one of them is refused.

```cpp
#include <Utilities/Math/Tuning/Apply.h>
```

## Use

```cpp
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>

using Tuned = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.Derivative(0.0f)
		.FixedRate(1000);
}>;

ResultStatus Retune(Tuned& tuned, const Tuning::Gains<float>& gains) {
	return Tuning::ApplyGains(tuned, gains);
}
```

`ApplyGains(controller, gains)` returns a `ResultStatus`:

| Result | Meaning |
|---|---|
| `ok` | All three gains are set. |
| `outOfRange` | A gain does not fit the controller's number type (a `double` gain of `1e300` on a `float` controller, for one). No gain is set, so the controller keeps its old proportional, integral and derivative gains. |

The three values are checked with the controller's `Check` functions, which answer what the `Set` functions would answer without setting anything. The gains are set only when all three checks pass.

## Refused at compile time

`ApplyGains` needs a controller with the proportional, the integral and the derivative module, and without a gain schedule, because those are the setters it calls. A controller without one of them is refused at compile time with a message that names `GainSetters`, so a gain is never skipped without a message.

## Sources

The application is the refusing setters of `PID::Controller` (`SetProportional`, `SetIntegral`, `SetDerivative` and their `Check` functions), and the gain forms are those of the rules: see [Rule](Rule.md) for the Ziegler-Nichols and Tyreus-Luyben constants and the SIMC form.
