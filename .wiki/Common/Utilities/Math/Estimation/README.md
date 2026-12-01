# Estimation

State estimators: a phase-locked loop for the angle and the speed of a measured angle. The blocks are configured like the PID
controller: a builder chain, and a module that is not in the chain has no code and no field in the image.

| Page | Contents |
|------|----------|
| [Pll](Pll.md) | The second-order phase-locked loop: the angle and speed in turns, the acceleration feedforward, the refused settings |
| [Dob](Dob.md) | The disturbance observer for a first-order nominal plant: the first- or second-order Q filter, the estimate and its lag |
| [Kalman](Kalman.md) | The linear Kalman filter of a fixed-size state: the sizes from the matrices, the control input, the run-time noise setters |

## Example

```cpp
#include <Utilities/Math/Estimation/Pll/Pll.h>

using AnglePll = Estimation::Pll<+[] {
	return Estimation::PllBuilder<float>()
		.Bandwidth(50.0f, 0.707f)
		.FixedRate(10000);
}>;

AnglePll anglePll;

void Tick(float encoderTurns) {
	anglePll.Update(encoderTurns);
}
```
