#include <Utilities/Math/Estimation/Orientation/Mahony.h>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// The sources: Mahony, Hamel, Pflimlin, "Nonlinear complementary filters on the special orthogonal group", IEEE TAC 53(5), 2008,
// the explicit filter of Section V, eqs. (32a) to (32c) in the matrix form and eqs. (48a) to (48c) in the quaternion form (the page's
// numbering follows the HAL preprint). The gains of the experiment are k_P = 1 rad/s and k_I = 0.3 rad/s^2 (printed p. 12, read on the
// page image). The quaternion correction of the filter is k_P omega_mes with omega_mes = sum_i k_i v_i x v_hat_i (eq. 32c). Eq. (48a)
// prints a factor of 1/2 in front of the same sum; the test of the first tick below derives the correction from the matrix form, and
// the page states that choice.
//
// Conventions. q maps body to earth: a vector in the earth frame is Rotate(q, body vector). The earth reference of gravity is the
// unit vector (0, 0, 1), so the accelerometer of a body at rest reads (0, 0, 1). The estimate of a reference in the body is
// Conjugate(q).Rotate(reference). The attitude moves by q' = q x (0, omega) / 2, with the corrected rate omega = gyro - bias +
// k_P omega_mes, and bias' = -k_I omega_mes, by the explicit Euler step and a renormalization (Mahony 2008, Section VI).
//
// The bounds of this test are derived before the run.
//
// Derived correction. The body is at identity and the estimate is Rot_x(theta) with theta = 0.05 rad. The gravity estimate is
// Conjugate(q).Rotate(0, 0, 1) = (0, sin theta, cos theta), so omega_mes = a x v_hat = (0, 0, 1) x (0, sin theta, cos theta) =
// (-sin theta, 0, 0). The check is exact to the rounding of the double: |omega_mes - (-sin 0.05, 0, 0)| < 1e-12.
//
// Tilt convergence (accelerometer only). With gravity along z and no gyro input, the error about the x axis obeys theta' = -k_P sin
// theta, whose solution is tan(theta/2) = tan(theta0/2) exp(-k_P t). For theta0 = 0.5 rad and t = 10 s, theta = 2 atan(tan(0.25)
// e^-10) = 2.3e-5 rad. The discrete step of 1 ms adds a small error on top of that, and the bound is 1e-3 rad, which is 40 times the
// continuous value. Yaw is not observed without the magnetometer, so only the tilt is checked for the accelerometer case.
//
// Magnetometer. With gravity along z and the earth field along x (orthogonal), the linearized error rate matrix is k_P (2 I - z z^T -
// x x^T) with smallest eigenvalue k_P. The error after 10 s is at most 0.36 e^-10 = 1.6e-5 rad; the bound is 1e-3 rad.
//
// Gyro only. A rotation at 1 rad/s about z with the matching accelerometer leaves the correction zero. The Euler step of the
// quaternion turns each tick by 2 atan(w dt / 2) = w dt - (w dt)^3 / 12 + ..., so 10^4 ticks of 1 ms lose 10^4 * 1e-3^3 / 12 = 8.3e-7
// rad. The bound is 1e-5 rad.
//
// Steady bias without the bias module. A gyro bias b = (0.01, 0, 0) rad/s and a static body give the fixed point omega_mes = -b / k_P
// exactly, so Correction() = (-0.01, 0, 0). The approach is at rate k_P, and after 30 s the residual is 0.01 e^-30 = 9.4e-16; the
// bound is 1e-9.
//
// Bias module. The same bias, with the module, is estimated: bias' = -k_I omega_mes, and the closed loop of the tilt error and the
// bias error has characteristic polynomial s^2 + k_P s + k_I (stable, both poles at real part -0.5 for k_P = 1, k_I = 0.3). The bias
// estimate must be within 5 percent of b after 5 / k_I = 16.67 s; the bound is 5e-4 (0.05 b).
//
// Float. The same tilt run in float must reach 5e-3 rad: the rounding per tick is about 1e-7, so 10^4 ticks add at most 1e-3 when
// the rounding does not cancel, and the bound is the stated 5e-3.
//
// Refusals: a non-positive k_P or NaN is refused with invalidParameter, a negative k_I with invalidParameter, a non-zero k_I without
// the GyroBias module with invalidParameter, and an infinite k_P with outOfRange. A refused gain is not stored, and the old gains stay.


namespace {


using Vector = ColumnVector<3, double>;


Vector Vec(double x, double y, double z) {
	return Vector{{ x, y, z }};
}


// The angle of the error quaternion of an estimate against the identity truth: 2 acos(|w|).
template<typename Scalar>
double ErrorAngle(const Quaternion<Scalar>& q) {
	double w = std::fabs(static_cast<double>(q.w));
	if (w > 1.0) {
		w = 1.0;
	}
	return 2.0 * std::acos(w);
}


template<typename Scalar>
Quaternion<Scalar> RotationX(Scalar angle) {
	return Quaternion<Scalar>::FromAxisAngle(ColumnVector<3, Scalar>{{ Scalar(1), Scalar(0), Scalar(0) }}, angle);
}


template<typename Scalar>
Quaternion<Scalar> RotationZ(Scalar angle) {
	return Quaternion<Scalar>::FromAxisAngle(ColumnVector<3, Scalar>{{ Scalar(0), Scalar(0), Scalar(1) }}, angle);
}


}


int main() {
	using Imu = Estimation::Mahony<+[] {
		return Estimation::MahonyBuilder<double>().Gains(1.0, 0.0);
	}>;

	using Marg = Estimation::Mahony<+[] {
		return Estimation::MahonyBuilder<double>().Gains(1.0, 0.0).Magnetometer();
	}>;

	using Gyro = Estimation::Mahony<+[] {
		return Estimation::MahonyBuilder<double>().Gains(1.0, 0.3).GyroBias();
	}>;

	const double dt = 1e-3;

	// The derived correction of a known small tilt, on the first tick.
	{
		Imu imu;
		imu.Reset(RotationX(0.05));
		imu.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		VHAL_CHECK_NEAR(imu.Correction()(0, 0), -std::sin(0.05), 1e-12);
		VHAL_CHECK_NEAR(imu.Correction()(1, 0), 0.0, 1e-12);
		VHAL_CHECK_NEAR(imu.Correction()(2, 0), 0.0, 1e-12);
	}

	// Tilt convergence from a 0.5 rad error about x, accelerometer only: 10 s at 1 kHz.
	{
		Imu imu;
		imu.Reset(RotationX(0.5));
		for (int k = 0; k < 10000; ++k) {
			imu.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		}
		VHAL_CHECK(ErrorAngle(imu.Attitude()) < 1e-3);
	}

	// The magnetometer: a yaw and a tilt error decay together, 10 s at 1 kHz.
	{
		Marg marg;
		marg.Reset(RotationZ(0.3) * RotationX(0.2));
		for (int k = 0; k < 10000; ++k) {
			marg.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), Vec(1.0, 0.0, 0.0), dt);
		}
		VHAL_CHECK(ErrorAngle(marg.Attitude()) < 1e-3);
	}

	// Gyro only: a rotation at 1 rad/s about z, with the accelerometer that matches it, keeps the attitude.
	{
		Imu imu;
		for (int k = 0; k < 10000; ++k) {
			imu.Update(Vec(0.0, 0.0, 1.0), Vec(0.0, 0.0, 1.0), dt);
		}
		const Quaternion<double> truth = RotationZ(10.0);
		const Quaternion<double> error = imu.Attitude() * truth.Conjugate();
		VHAL_CHECK(ErrorAngle(error) < 1e-5);
	}

	// Steady bias without the module: the correction is -b / k_P at the fixed point, after 30 s.
	{
		Imu imu;
		for (int k = 0; k < 30000; ++k) {
			imu.Update(Vec(0.01, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		}
		VHAL_CHECK_NEAR(imu.Correction()(0, 0), -0.01, 1e-9);
	}

	// The bias module estimates a constant bias within 5 percent after 5 / k_I seconds.
	{
		Gyro gyro;
		const int ticks = 16667;
		for (int k = 0; k < ticks; ++k) {
			gyro.Update(Vec(0.01, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		}
		VHAL_CHECK_NEAR(gyro.Bias()(0, 0), 0.01, 5e-4);
		VHAL_CHECK_NEAR(gyro.Bias()(1, 0), 0.0, 5e-4);
		VHAL_CHECK_NEAR(gyro.Bias()(2, 0), 0.0, 5e-4);
	}

	// A zero accelerometer norm skips the update: the attitude is kept.
	{
		Imu imu;
		imu.Reset(RotationX(0.5));
		const Quaternion<double> before = imu.Attitude();
		imu.Update(Vec(1.0, 0.0, 0.0), Vec(0.0, 0.0, 0.0), dt);
		VHAL_CHECK_NEAR(imu.Attitude().w, before.w, 0.0);
		VHAL_CHECK_NEAR(imu.Attitude().x, before.x, 0.0);
	}

	// An infinite accelerometer is not a sample either: the update is skipped and the attitude is kept, not turned to NaN.
	{
		const double inf = std::numeric_limits<double>::infinity();
		Imu imu;
		imu.Reset(RotationX(0.5));
		const Quaternion<double> before = imu.Attitude();
		imu.Update(Vec(1.0, 0.0, 0.0), Vec(inf, 0.0, 0.0), dt);
		VHAL_CHECK_NEAR(imu.Attitude().w, before.w, 0.0);
		VHAL_CHECK_NEAR(imu.Attitude().x, before.x, 0.0);
		VHAL_CHECK_NEAR(imu.Attitude().y, before.y, 0.0);
		VHAL_CHECK_NEAR(imu.Attitude().z, before.z, 0.0);
	}

	// An infinite magnetometer skips the magnetometer term only: the result is the one with a zero field, where the term is skipped too.
	{
		const double inf = std::numeric_limits<double>::infinity();
		Marg skipped;
		Marg infinite;
		skipped.Reset(RotationX(0.5));
		infinite.Reset(RotationX(0.5));
		skipped.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), Vec(0.0, 0.0, 0.0), dt);
		infinite.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), Vec(inf, 0.0, 0.0), dt);
		VHAL_CHECK_NEAR(infinite.Attitude().w, skipped.Attitude().w, 0.0);
		VHAL_CHECK_NEAR(infinite.Attitude().x, skipped.Attitude().x, 0.0);
		VHAL_CHECK_NEAR(infinite.Attitude().y, skipped.Attitude().y, 0.0);
		VHAL_CHECK_NEAR(infinite.Attitude().z, skipped.Attitude().z, 0.0);
	}

	// A NaN gyro sample skips the update, so neither the attitude nor the bias is made NaN: after a reset the bias module converges.
	{
		Gyro gyro;
		gyro.Update(Vec(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		gyro.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		gyro.Reset(RotationX(0.5));
		for (int k = 0; k < 30000; ++k) {
			gyro.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		}
		VHAL_CHECK(ErrorAngle(gyro.Attitude()) < 1e-3);
		VHAL_CHECK(std::isfinite(gyro.Bias()(0, 0)));
	}

	// The refusals of the gains.
	{
		Gyro gyro;
		VHAL_CHECK_EQ(gyro.SetGains(0.0, 0.3), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(gyro.SetGains(-1.0, 0.3), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(gyro.SetGains(std::numeric_limits<double>::quiet_NaN(), 0.3), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(gyro.SetGains(1.0, -0.1), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(gyro.SetGains(std::numeric_limits<double>::infinity(), 0.3), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(gyro.ProportionalGain(), 1.0, 0.0);
		VHAL_CHECK_NEAR(gyro.IntegralGain(), 0.3, 0.0);
		VHAL_CHECK_EQ(gyro.SetGains(2.0, 0.5), ResultStatus::ok);
		VHAL_CHECK_NEAR(gyro.ProportionalGain(), 2.0, 0.0);
	}
	{
		Imu imu;
		VHAL_CHECK_EQ(imu.SetGains(1.0, 0.3), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(imu.SetGains(1.0, 0.0), ResultStatus::ok);
	}

	// The same tilt run in float.
	{
		using Single = Estimation::Mahony<+[] {
			return Estimation::MahonyBuilder<float>().Gains(1.0f, 0.0f);
		}>;

		Single single;
		single.Reset(RotationX(0.5f));
		for (int k = 0; k < 10000; ++k) {
			single.Update(ColumnVector<3, float>{{ 0.0f, 0.0f, 0.0f }}, ColumnVector<3, float>{{ 0.0f, 0.0f, 1.0f }}, 1e-3f);
		}
		VHAL_CHECK(ErrorAngle(single.Attitude()) < 5e-3);

		// A positive double gain that is below the float range would be stored as zero, which silences the accelerometer: it is refused.
		VHAL_CHECK_EQ(single.SetGains(1e-50, 0.0), ResultStatus::invalidParameter);
		VHAL_CHECK_NEAR(single.ProportionalGain(), 1.0f, 0.0);
	}

	return VhalCheck::Finish("TestMahony");
}
