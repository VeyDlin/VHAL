# Gains

`Tuning::Gains<RealType>` is the result of a tuning rule: the gains of a PID controller in the parallel form, which is the form the controller stores.

```cpp
#include <Utilities/Math/Tuning/Gains.h>
```

| Member | Meaning |
|---|---|
| `proportional` | The proportional gain `Kp`. |
| `integral` | The integral gain `Ki = Kp / Ti`. |
| `derivative` | The derivative gain `Kd = Kp Td`. |

All three members start at zero, so a rule that does not use a term (the proportional-only form has no integral or derivative) leaves that member zero.

`RealType` is `float` or `double`. The rules of [Rule](Rule.md) return it.

```cpp
#include <Utilities/Math/Tuning/Gains.h>

float ParallelSum(float kp, float ti) {
	Tuning::Gains<float> gains;
	gains.proportional = kp;
	gains.integral = kp / ti;
	return gains.proportional + gains.integral + gains.derivative;
}
```
