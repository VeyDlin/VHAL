# Madgwick

A gradient-descent attitude filter on a quaternion. The gyro integrates the attitude, and one normalized gradient step per tick
corrects it toward the accelerometer, and with the magnetometer toward the field. The header is
`Utilities/Math/Estimation/Orientation/Madgwick.h`.

## Smallest configuration

The accelerometer only (the IMU step). The yaw is not observed, as with Mahony.

```cpp
#include <Utilities/Math/Estimation/Orientation/Madgwick.h>

using AttitudeMadgwick = Estimation::Madgwick<+[] {
	return Estimation::MadgwickBuilder<float>()
		.Beta(0.1f);
}>;

AttitudeMadgwick attitude;

void Loop(const ColumnVector<3, float>& gyro, const ColumnVector<3, float>& accel, float dt) {
	attitude.Update(gyro, accel, dt);
	Quaternion<float> q = attitude.Attitude();
	(void)q;
}
```

## Largest configuration

The magnetometer step (the MARG step): the field joins the gradient, and the yaw is corrected.

```cpp
#include <Utilities/Math/Estimation/Orientation/Madgwick.h>

using AttitudeMarg = Estimation::Madgwick<+[] {
	return Estimation::MadgwickBuilder<float>()
		.Beta(0.1f)
		.Magnetometer();
}>;

AttitudeMarg attitudeMarg;

void Loop(const ColumnVector<3, float>& gyro, const ColumnVector<3, float>& accel, const ColumnVector<3, float>& mag, float dt) {
	attitudeMarg.Update(gyro, accel, mag, dt);
	Quaternion<float> q = attitudeMarg.Attitude();
	(void)q;
}
```

With the magnetometer the update takes the field too; without it, the update takes the gyro and the accelerometer.

## Builder

| Step | Meaning | Rule |
|------|---------|------|
| `Beta(beta)` | The gain of the gradient step | Required. Zero or more |
| `Magnetometer()` | The magnetometer step: the field objective joins the gradient | `Update` takes the field |

A module that is not in the chain has no code and no field in the filter. The builder checks its rules when the filter is defined; the
messages start with `Madgwick: `.

## Equations

The report (Madgwick, "An efficient orientation filter for inertial and inertial/magnetic sensor arrays", University of Bristol, 30 April
2010), with the attitude q = (w, x, y, z), maps the body to the earth.

- Gravity objective (eq. 25): `f_g = R(q)^T e_z - a`, with `a` the unit accelerometer. Its Jacobian (eq. 26) is the 3 by 4 matrix
  `J_g = [-2y 2z -2w 2x; 2x 2w 2z 2y; 0 -4x -4y 0]`.
- Field objective (eq. 29): `f_b = R(q)^T b - m`, with `b = (sqrt(hx^2 + hy^2), 0, hz)` and `h = q m q*` for the unit measured field `m`.
  Its Jacobian (eq. 30) is the closed form in the source, checked by the test against the central differences.
- Gradient (eq. 34): `grad = J_g^T f_g` with the accelerometer, and `grad = J_g^T f_g + J_b^T f_b` with the magnetometer. The second form
  is the stacked objective's gradient. The report's eq. 32 prints the stacked Jacobian with a transposed block, which is inconsistent with
  the 6 by 1 objective of its eq. 31; the stacked reading is derived and the test checks it.
- Step (eqs. 42 to 44): `q' = (1/2) q (0, omega) - beta grad / |grad|`, then `q <- normalize(q + q' dt)`. The gyro rate `omega` is the
  measured rate in the body; the explicit Euler step is the report's.
- Gain (eq. 50): `beta = sqrt(3/4) omega_beta`, with `omega_beta` the estimated mean gyro error per axis. The gain is given directly.

The normalized gradient has unit length, so the correction moves the attitude at a fixed rate beta on the quaternion, whatever the error.
Near the equilibrium the attitude chatters within one step of beta dt.

A zero or NaN accelerometer norm skips the whole update, and the attitude is kept. A zero gradient adds no correction, and the gyro
integration still runs. A zero or NaN magnetometer norm leaves the magnetometer term out of that tick.

## Accuracy

The gradient step has no closed-form error law; the test checks the derived first tick, and the settling of a tilt or a yaw error to a
band of 4 beta dt. From an error of 0.5 rad, with beta = 0.1, the angle reaches the band in 2.5 s and stays inside it.

The Madgwick ICORR 2011 paper (Madgwick, Harrison, Vaidyanathan) was not read. The equations follow the 2010 report.

## Members

```cpp
#include <Utilities/Math/Estimation/Orientation/Madgwick.h>

using AttitudeMarg = Estimation::Madgwick<+[] {
	return Estimation::MadgwickBuilder<float>()
		.Beta(0.1f)
		.Magnetometer();
}>;

AttitudeMarg attitudeMarg;

void Use() {
	attitudeMarg.Reset(Quaternion<float>{});                    // the attitude, normalized; the correction is cleared
	Quaternion<float> q = attitudeMarg.Attitude();              // the body to earth attitude
	ColumnVector<4, float> gradient = attitudeMarg.Correction();   // the normalized gradient of the last tick
	float beta = attitudeMarg.Beta();                           // the gain
	ResultStatus status = attitudeMarg.SetBeta(0.05f);          // refused: a negative beta, or a value that is not finite
	(void)q;
	(void)gradient;
	(void)beta;
	(void)status;
}
```

`SetBeta` is refused with `invalidParameter` when beta is negative, and with `outOfRange` when it is NaN or infinite. The old value stays
(R1).

## Cost

Cortex-M4 (hard FPU) and Cortex-M0+ (no FPU), at -Os, measured by the size test with the baseline subtracted:

| Configuration | M4 text | M4 RAM | M0+ text | M0+ RAM |
|---|---:|---:|---:|---:|
| Beta; accelerometer | 1068 | 36 | 5304 | 36 |
| Beta and magnetometer (MARG) | 1676 | 36 | 6080 | 36 |

The RAM is the attitude (16 B), the correction (16 B) and the gain (4 B), which sum to the measured 36 bytes.

## Sources

- Madgwick, S. O. H., "An efficient orientation filter for inertial and inertial/magnetic sensor arrays", University of Bristol internal
  report, 30 April 2010, eqs. 1 to 51, sections 1 to 5.0. Eqs. 12, 13, 25, 26, 29, 30, 33, 34, 36, 38, 42 to 44 and 50 are the ones this
  filter implements. The appendices (C code) were not read.
