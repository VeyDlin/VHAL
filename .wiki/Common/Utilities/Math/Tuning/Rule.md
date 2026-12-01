# Rule

Tuning rules are plain functions in `Tuning::Rule`. Each takes the result of a tuner, or a model, and returns the gains of a PID controller. They keep no state and have no builder: the form and the number type are template arguments.

```cpp
#include <Utilities/Math/Tuning/Rule.h>
#include <Utilities/Math/Tuning/Model/Fopdt.h>
```

## Rules

| Function | Input | Forms | Source |
|---|---|---|---|
| `ZieglerNichols<RealType, Form>(Ku, Pu)` | Ultimate gain and period | `P`, `PI`, `PID` | Ziegler and Nichols (1942), as restated in the chart of Co (Michigan Technological University) |
| `TyreusLuyben<RealType, Form>(Ku, Pu)` | Ultimate gain and period | `PI`, `PID` | Tyreus and Luyben (1992), as restated in the chart of Co |
| `Simc<RealType, Form>(model, closedLoopTimeConstant)` | A `Fopdt` model and the closed-loop time constant | `PI` | Skogestad (2003), eqs. (23) and (24) |

`Form` is `Tuning::Form::P`, `Tuning::Form::PI` or `Tuning::Form::PID`. The Tyreus-Luyben rule has no proportional-only form, and SIMC is given here for PI only, so the other forms do not compile.

The rules return `Gains` in the parallel form that a PID controller stores (see [Gains](Gains.md)). A field the form does not use is zero.

## Refusals

| Case | Result |
|---|---|
| `Form::P` with `TyreusLuyben` | Compile error: "Tyreus-Luyben has no proportional-only rule: use PI or PID" |
| `Form::P` or `Form::PID` with `Simc` | Compile error: "SIMC here is the PI rule: the PID rule needs a second-order model" |
| `Ku` or `Pu` not greater than zero | Stops the program (`SystemAssert`) |
| Closed-loop time constant not greater than zero | Stops the program (`SystemAssert`) |

The model refuses its own values in its constructor: the gain and the time constant are greater than zero, and the dead time is zero or more.

## Example

```cpp
#include <Utilities/Math/Tuning/Rule.h>
#include <Utilities/Math/Tuning/Model/Fopdt.h>

float TuneFromResults(float ultimateGain, float ultimatePeriod) {
	Tuning::Gains<float> ziegler = Tuning::Rule::ZieglerNichols<float, Tuning::Form::PID>(ultimateGain, ultimatePeriod);
	Tuning::Gains<float, Tuning::Form::PI> tyreus = Tuning::Rule::TyreusLuyben<float, Tuning::Form::PI>(ultimateGain, ultimatePeriod);

	Tuning::Fopdt<float> model(1.5f, 20.0f, 2.0f);
	Tuning::Gains<float, Tuning::Form::PI> simc = Tuning::Rule::Simc<float, Tuning::Form::PI>(model, 8.0f);

	return ziegler.proportional + tyreus.integral + simc.derivative;
}
```

The gains then go to the controller, through its setters, which refuse a value and keep the old one (the `result` of a tuner and a `controller` of the PID module are the caller's):

```text
Tuning::Gains<float, Tuning::Form::PI> gains = Tuning::Rule::ZieglerNichols<float, Tuning::Form::PI>(result.gain, result.period);
ResultStatus status = controller.SetProportional(gains.proportional);
ResultStatus integralStatus = controller.SetIntegral(gains.integral);
```

## Formulas

With `Ku` the ultimate gain and `Pu` the ultimate period:

| Rule | Proportional `Kp` | Integral time `Ti` | Derivative time `Td` |
|---|---|---|---|
| Ziegler-Nichols P | `Ku / 2` | | |
| Ziegler-Nichols PI | `Ku / 2.2` | `Pu / 1.2` | |
| Ziegler-Nichols PID | `Ku / 1.7` | `Pu / 2` | `Pu / 8` |
| Tyreus-Luyben PI | `Ku / 3.2` | `2.2 Pu` | |
| Tyreus-Luyben PID | `Ku / 2.2` | `2.2 Pu` | `Pu / 6.3` |

The series-form rule `Kc (Ti s + 1) (Td s + 1) / (Ti s)` is converted to the parallel form by matching coefficients: `Kp = Kc (Ti + Td) / Ti`, `Ki = Kc / Ti`, `Kd = Kc Td`.

SIMC, with a first-order plus dead time model of gain `K`, time constant `tau1` and dead time `theta`, and closed-loop time constant `tauc`:

```text
Kp = tau1 / (K (tauc + theta))
Ti = min(tau1, 4 (tauc + theta))
Ki = Kp / Ti
```
