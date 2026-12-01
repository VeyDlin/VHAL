# Apply

Applies the gains of a rule to a `PID::Controller` through its refusing setters. The rules of [Rule](Rule.md) return `Gains`, in the parallel form the controller stores (`Ki = Kp / Ti`, `Kd = Kp Td`), and the form of the gains is part of their type. A rule's result is then applied in one call, and the controller keeps all of its old gains when any one of them is refused.

```cpp
#include <Utilities/Math/Tuning/Apply.h>
```

## Use

A PID rule's gains are applied to a controller with the proportional, the integral and the derivative module:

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

A PI rule's gains are applied to a PI controller, which has no derivative module, and to a PID controller too:

```cpp
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/Tuning/Apply.h>

using Pi = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.0f)
		.FixedRate(1000);
}>;

ResultStatus RetunePi(Pi& pi, const Tuning::Gains<float, Tuning::Form::PI>& gains) {
	return Tuning::ApplyGains(pi, gains);
}
```

`ApplyGains(controller, gains)` returns a `ResultStatus`:

| Result | Meaning |
|---|---|
| `ok` | All the gains of the form are set. |
| `outOfRange` | A gain does not fit the controller's number type (a `double` gain of `1e300` on a `float` controller, for one). No gain is set, so the controller keeps its old proportional, integral and derivative gains. |

The values are checked with the controller's `Check` functions, which answer what the `Set` functions would answer without setting anything. The gains are set only when all the checks pass.

## The form

The form of the gains says which terms are set:

| Form | Set on the controller | Module of the controller that is set to zero |
|---|---|---|
| `Form::P` | the proportional gain | the integral and the derivative module |
| `Form::PI` | the proportional and the integral gain | the derivative module |
| `Form::PID` | all three gains | none |

A module the controller has and the form does not use is set to zero through its setter, so a PI rule's gains on a PID controller leave its derivative gain at zero. The field of the gains that the form does not use is not read: a `Tuning::Gains<float, Tuning::Form::PI>` holds no derivative for the rule to set.

## Refused at compile time

`ApplyGains` needs the modules the form uses, and a controller without one of them is refused at compile time with a message that names the missing module:

| Case | Message |
|---|---|
| a PI or PID rule on a controller without the integral module | `a PI or PID rule needs the integral module of the controller` |
| a PID rule on a controller without the derivative module (a PI controller) | `a PID rule needs the derivative module of the controller` |
| a controller without a constant proportional gain (a gain-scheduled controller, or one without the proportional module) | `the controller has no constant proportional gain` |

A gain-scheduled controller takes its gains from its table at the schedule value, so a rule's constant gains are not applied to it.

## Sources

The application is the refusing setters of `PID::Controller` (`SetProportional`, `SetIntegral`, `SetDerivative` and their `Check` functions), and the gain forms are those of the rules: see [Rule](Rule.md) for the Ziegler-Nichols and Tyreus-Luyben constants and the SIMC form.
