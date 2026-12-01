# Mahony

An attitude filter on a quaternion, corrected by the accelerometer, with the magnetometer for yaw and a gyro bias estimate as options.
The header is `Utilities/Math/Estimation/Orientation/Mahony.h`.

## Smallest configuration

Gyro and accelerometer, with the proportional and integral gain. No gyro bias, no magnetometer. The integral gain is zero here, as it
must be without the bias module.

```cpp
#include <Utilities/Math/Estimation/Orientation/Mahony.h>

using AttitudeMahony = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>()
		.Gains(1.0f, 0.0f);
}>;

AttitudeMahony attitude;

void Loop(const ColumnVector<3, float>& gyro, const ColumnVector<3, float>& accel, float dt) {
	attitude.Update(gyro, accel, dt);
	Quaternion<float> q = attitude.Attitude();
	(void)q;
}
```

## Largest configuration

The gyro bias module and the magnetometer. The integral gain is the bias gain, and the magnetometer term corrects the yaw.

```cpp
#include <Utilities/Math/Estimation/Orientation/Mahony.h>

using AttitudeFull = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>()
		.Gains(1.0f, 0.3f)
		.GyroBias()
		.Magnetometer();
}>;

AttitudeFull attitudeFull;

void Loop(const ColumnVector<3, float>& gyro, const ColumnVector<3, float>& accel, const ColumnVector<3, float>& mag, float dt) {
	attitudeFull.Update(gyro, accel, mag, dt);
	Quaternion<float> q = attitudeFull.Attitude();
	ColumnVector<3, float> bias = attitudeFull.Bias();
	(void)q;
	(void)bias;
}
```

With the magnetometer the update takes the field too; without it, the update takes the gyro and the accelerometer.

## Builder

| Step | Meaning | Rule |
|------|---------|------|
| `Gains(proportional, integral)` | The proportional gain k_P in rad/s and the integral gain k_I in rad/s^2 | Required. The proportional gain above zero, the integral gain zero or more |
| `GyroBias()` | The bias module: the integral term estimates the gyro bias, and `Bias()` and `ResetBias()` are declared | The integral gain needs this module: without it a non-zero integral gain is refused |
| `Magnetometer()` | The magnetometer term, which corrects the yaw | `Update` takes the field |

A module that is not in the chain has no code and no field in the filter.

The builder checks its rules when the filter is defined. The messages start with `Mahony: `.

## Equations

The explicit complementary filter of Mahony, Hamel and Pflimlin (IEEE Trans. Autom. Control 53(5), 2008), Section V, eqs. (32a) to
(32c), with unit weights (k_i = 1) on each measured direction. The quaternion form is the one the implementation uses.

- The measured directions are the normalized accelerometer `a` in the body and, with the magnetometer, the normalized field `m`.
- The estimated directions are the earth references taken into the body by the conjugate of the attitude q: gravity `(0, 0, 1)` for
  the accelerometer, and for the magnetometer the horizontal part of the field in the earth frame, `b = (sqrt(hx^2 + hy^2), 0, hz)` with
  `h = q m q*`.
- The correction is `omega_mes = a x v_a + m x v_m` (the second term only with the magnetometer).
- The rate is `omega = gyro - bias + k_P omega_mes`, the attitude moves by `q' = (1/2) q (0, omega)`, and the bias by
  `bias' = -k_I omega_mes`. The step is explicit Euler, and the quaternion is renormalized after it (Section VI of the paper).

The correction of the paper's quaternion form (eq. 48a) carries a factor 1/2 in front of the sum that eq. 32c does not. The filter here
uses the matrix form (eq. 32c). With it the gain means what the page says: for a small tilt error theta about one axis, the correction
is `k_P theta`. The factor is checked by the test on the first tick, with a tilt of 0.05 rad.

Without the magnetometer, the yaw is not observed (the paper's Corollary 5.2): the accelerometer fixes the tilt, and the yaw of a
filter with the accelerometer alone drifts with the gyro.

## Accuracy and gains

The paper's experiments use k_P = 1 rad/s and k_I = 0.3 rad/s^2 (Section VI, printed p. 12), at 25 Hz and 50 Hz. The gains are the
defaults of the largest configuration above. The paper states no sampling condition: the implementation note is the Euler step with the
renormalization.

Linearized about the true attitude with the accelerometer alone, a tilt error decays at rate k_P: theta' = -k_P sin theta. With the
magnetometer and orthogonal gravity and field, the error decays at rate k_P at least. The gyro bias estimate and the tilt form a loop
with characteristic polynomial `s^2 + k_P s + k_I`, stable for the positive gains.

A zero or NaN accelerometer norm skips the whole update, and the attitude is kept. A zero or NaN magnetometer norm skips the
magnetometer term for that tick.

## Members

```cpp
#include <Utilities/Math/Estimation/Orientation/Mahony.h>

using AttitudeFull = Estimation::Mahony<+[] {
	return Estimation::MahonyBuilder<float>()
		.Gains(1.0f, 0.3f)
		.GyroBias()
		.Magnetometer();
}>;

AttitudeFull attitudeFull;

void Use() {
	attitudeFull.Reset(Quaternion<float>{});                   // the attitude, normalized; the correction is cleared, the bias kept
	attitudeFull.ResetBias();                                  // GyroBias() only: the bias is cleared to zero
	Quaternion<float> q = attitudeFull.Attitude();             // the body to earth attitude
	ColumnVector<3, float> correction = attitudeFull.Correction();   // the correction of the last tick, rad/s
	ColumnVector<3, float> bias = attitudeFull.Bias();         // GyroBias() only: the estimated gyro bias, rad/s
	float kp = attitudeFull.ProportionalGain();
	float ki = attitudeFull.IntegralGain();
	ResultStatus status = attitudeFull.SetGains(1.0f, 0.3f);   // refused: a gain that is not positive, a negative integral gain
	(void)q;
	(void)correction;
	(void)bias;
	(void)kp;
	(void)ki;
	(void)status;
}
```

`SetGains` is refused with `invalidParameter` when the proportional gain is not above zero or is NaN, when the integral gain is negative
or NaN, and when the integral gain is not zero without `GyroBias()`. An infinite gain is refused with `outOfRange`. The old gains stay (R1).

## Cost

Cortex-M4 (hard FPU) and Cortex-M0+ (no FPU), at -Os, measured by the size test with the baseline subtracted:

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Gains; gyro and accelerometer | 744 | 36 | 4952 | 36 |
| Gains; gyro bias and magnetometer | 1064 | 48 | 5484 | 48 |

The RAM is the attitude (16 B), the correction (12 B), the two gains (8 B) and, with the bias module, the bias (12 B).

## Sources

- Mahony, R., Hamel, T., Pflimlin, J.-M., "Nonlinear complementary filters on the special orthogonal group", IEEE Trans. Autom.
  Control 53(5), 2008. The preprint (hal-00488376) was read in full; the equations are numbered as the preprint: eqs. (5), (12a) to
  (13c), (29) to (32c), (45) to (48c). Section VI and the printed p. 12 for the gains.
