# Estimation

State estimators: the Kalman filters for a fixed-size state, the attitude filters of Mahony and Madgwick on a quaternion, the
phase-locked loop for the angle and speed of a measured angle, the disturbance observer, and Levant's robust differentiator. The blocks
are configured like the PID controller: a builder chain, and a module that is not in the chain has no code and no field in the image.

| Page | Contents |
|------|----------|
| [Kalman](Kalman.md) | The linear Kalman filter of a fixed-size state: the sizes from the matrices, the control input, the Joseph form, the steady gain |
| [ExtendedKalman](ExtendedKalman.md) | The extended Kalman filter: the model and the Jacobian as types, the noise, the refusals of a model or Jacobian that does not fit |
| [Mahony](Mahony.md) | The explicit complementary filter on the quaternion: the proportional and integral gain, the gyro bias and the magnetometer |
| [Madgwick](Madgwick.md) | The gradient-descent filter on the quaternion: the gain beta, the accelerometer step and the magnetometer step |
| [Pll](Pll.md) | The second-order phase-locked loop: the angle and speed in turns, the acceleration feedforward, the refused settings |
| [Dob](Dob.md) | The disturbance observer for a first-order nominal plant: the first- or second-order Q filter, the estimate and its lag |
| [Levant](Levant.md) | The robust exact differentiator of the first order: the derivative of a signal, once per tick |

Levant's second order is not built yet. The Mahony and Madgwick pages document the configurations of the owner's approved set.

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
