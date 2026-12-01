# Gains

`Tuning::Gains<RealType, Form>` is the result of a tuning rule: the gains of a PID controller in the parallel form, which is the form the controller stores. The form says which terms the rule gives, and it is part of the type, so a PI rule's gains cannot be applied to a controller by mistake: [Apply](Apply.md) checks it at compile time.

```cpp
#include <Utilities/Math/Tuning/Gains.h>
```

| Member | Meaning |
|---|---|
| `proportional` | The proportional gain `Kp`. |
| `integral` | The integral gain `Ki = Kp / Ti`. |
| `derivative` | The derivative gain `Kd = Kp Td`. |

`Form` is one of `Tuning::Form::P`, `Tuning::Form::PI` and `Tuning::Form::PID`. The form defaults to `PID`, so `Tuning::Gains<float>` is the gains of the PID form.

A field the form does not use is zero when a rule returns it, so a rule that does not use a term (the proportional-only form has no integral or derivative) leaves that member zero. A field that the user sets by hand and the form does not use is not read by [Apply](Apply.md), which sets the controller's module of that term to zero.

`RealType` is `float` or `double`. The rules of [Rule](Rule.md) return it.

```cpp
#include <Utilities/Math/Tuning/Gains.h>

float ParallelSum(float kp, float ti) {
	Tuning::Gains<float, Tuning::Form::PI> gains;
	gains.proportional = kp;
	gains.integral = kp / ti;
	return gains.proportional + gains.integral;
}
```
