#include <Utilities/Math/Estimation/Orientation/Madgwick.h>
#include <Utilities/Math/Geometry/Quaternion.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// The sources: Madgwick, "An efficient orientation filter for inertial and inertial/magnetic sensor arrays", University of Bristol
// internal report, 30 April 2010 (x-io). The gravity objective f_g (eq. 25) and its Jacobian J_g (eq. 26), the magnetic objective f_b
// (eq. 29) and its Jacobian J_b (eq. 30), the gradient of the stacked objective (eqs. 31, 32, 34, read with the stacked Jacobian), the
// normalized gradient step (eqs. 42 to 44): q' = (1/2) q (0, omega) - beta grad / |grad|, and the gain beta (eq. 50). The ICORR 2011
// paper was not read; the report's numbering is used.
//
// The bounds of this test are derived before the run.
//
// Jacobians. Each entry of J_g and J_b, closed form, is checked against the central difference of f in q, with step 1e-6: the
// truncation error is h^2 f''' / 6, about 1e-13 for these magnitudes, and the rounding is 1e-16 / h = 1e-10, so the bound is 1e-7.
//
// Derived first tick. The estimate is Rot_x(theta) with theta = 0.05 rad, the body at identity, the accelerometer (0, 0, 1). With
// s = sin(theta/2) and c = cos(theta/2), the gravity estimate is (0, sin theta, cos theta), f_g = (0, sin theta, cos theta - 1), and the
// gradient J_g^T f_g is (2 s sin theta, 2 c sin theta - 4 s (cos theta - 1), 0, 0) = 4 s (s c, 1 + s^2, 0, 0) in (w, x, y, z), so the
// normalized gradient is (s c, 1 + s^2, 0, 0) / sqrt(s^2 c^2 + (1 + s^2)^2). The check is to 1e-12.
//
// Tilt convergence. The normalized gradient has unit length, so the correction does not shrink with the error: the attitude moves at
// the constant rate beta on the quaternion, which is 2 beta in the angle, until it reaches the equilibrium, and then it chatters within
// one step of beta dt. From 0.5 rad with beta = 0.1, the angle reaches the band in 0.5 / (2 beta) = 2.5 s. The bound after 10 s is
// 4 beta dt = 4e-4 rad: twice the one-step angle 2 beta dt, doubled for the overshoot of the chatter.
//
// Magnetometer. The yaw is a second error that the same argument bounds: from 0.3 rad, the yaw reaches the band in 0.3 / (2 beta) =
// 1.5 s, and the bound after 20 s is 4e-4 rad.
//
// Gyro only (beta = 0). The rotation at 1 rad/s about z keeps the attitude as in the Mahony test: 10^4 ticks of 1 ms lose 8.3e-7 rad;
// the bound is 1e-5 rad.
//
// Float. The tilt run in float: the same 4e-4 chatter bound, plus the rounding of 10^4 ticks at 1e-7 each, which is 1e-3 at most, so the
// bound is 2e-3.
//
// Refusals: a negative beta is refused with invalidParameter; a NaN or an infinite beta with outOfRange. A refused beta is not stored, and the old beta stays.


namespace {


using Vector = ColumnVector<3, double>;


Vector Vec(double x, double y, double z) {
	return Vector{{ x, y, z }};
}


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


// The quaternion with one component moved by delta: 0 is w, 1 is x, 2 is y, 3 is z.
Quaternion<double> Moved(const Quaternion<double>& q, int component, double delta) {
	Quaternion<double> moved = q;
	switch (component) {
		case 0:
			moved.w += delta;
			break;
		case 1:
			moved.x += delta;
			break;
		case 2:
			moved.y += delta;
			break;
		default:
			moved.z += delta;
			break;
	}
	return moved;
}


// Checks a 3 by 4 Jacobian against the central difference of its objective in each quaternion component.
template<typename Objective, typename Jacobian>
void CheckJacobian(const Quaternion<double>& q, Objective objective, Jacobian jacobian) {
	const double step = 1e-6;
	const Matrix<3, 4, double> analytic = jacobian(q);
	for (int column = 0; column < 4; ++column) {
		const ColumnVector<3, double> plus = objective(Moved(q, column, step));
		const ColumnVector<3, double> minus = objective(Moved(q, column, -step));
		for (int row = 0; row < 3; ++row) {
			const double numeric = (plus(row, 0) - minus(row, 0)) / (2.0 * step);
			VHAL_CHECK_NEAR(analytic(row, column), numeric, 1e-7);
		}
	}
}


}


int main() {
	using Imu = Estimation::Madgwick<+[] {
		return Estimation::MadgwickBuilder<double>().Beta(0.1);
	}>;

	using Marg = Estimation::Madgwick<+[] {
		return Estimation::MadgwickBuilder<double>().Beta(0.1).Magnetometer();
	}>;

	using Gyro = Estimation::Madgwick<+[] {
		return Estimation::MadgwickBuilder<double>().Beta(0.0);
	}>;

	const double dt = 1e-3;

	// The Jacobians of both objectives, against the central differences of the objectives.
	{
		const Quaternion<double> q = Quaternion<double>{ 0.8, 0.3, -0.4, 0.2 }.Normalized();
		const Vector accel = Vec(0.1, -0.2, 0.9);
		const Vector field = Vec(0.6, 0.0, 0.8);
		const Vector mag = Vec(0.3, 0.5, 0.8);

		CheckJacobian(q,
			[&accel](const Quaternion<double>& p) {
				return Estimation::MadgwickDetail::GravityError(p, accel);
			},
			[](const Quaternion<double>& p) {
				return Estimation::MadgwickDetail::GravityJacobian(p);
			});

		CheckJacobian(q,
			[&field, &mag](const Quaternion<double>& p) {
				return Estimation::MadgwickDetail::FieldError(p, field, mag);
			},
			[&field](const Quaternion<double>& p) {
				return Estimation::MadgwickDetail::FieldJacobian(p, field);
			});
	}

	// The derived normalized gradient of a known small tilt, on the first tick.
	{
		Imu imu;
		imu.Reset(RotationX(0.05));
		imu.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		const double s = std::sin(0.025);
		const double c = std::cos(0.025);
		const double norm = std::sqrt(s * s * c * c + (1.0 + s * s) * (1.0 + s * s));
		VHAL_CHECK_NEAR(imu.Correction()(0, 0), s * c / norm, 1e-12);
		VHAL_CHECK_NEAR(imu.Correction()(1, 0), (1.0 + s * s) / norm, 1e-12);
		VHAL_CHECK_NEAR(imu.Correction()(2, 0), 0.0, 1e-12);
		VHAL_CHECK_NEAR(imu.Correction()(3, 0), 0.0, 1e-12);
	}

	// Tilt convergence from a 0.5 rad error about x, accelerometer only: 10 s at 1 kHz.
	{
		Imu imu;
		imu.Reset(RotationX(0.5));
		for (int k = 0; k < 10000; ++k) {
			imu.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), dt);
		}
		VHAL_CHECK(ErrorAngle(imu.Attitude()) < 4e-4);
	}

	// The magnetometer: a yaw and a tilt error decay together, 20 s at 1 kHz.
	{
		Marg marg;
		marg.Reset(RotationZ(0.3) * RotationX(0.2));
		for (int k = 0; k < 20000; ++k) {
			marg.Update(Vec(0.0, 0.0, 0.0), Vec(0.0, 0.0, 1.0), Vec(1.0, 0.0, 0.0), dt);
		}
		VHAL_CHECK(ErrorAngle(marg.Attitude()) < 4e-4);
	}

	// Gyro only: a rotation at 1 rad/s about z, with the accelerometer that matches it, keeps the attitude.
	{
		Gyro gyro;
		for (int k = 0; k < 10000; ++k) {
			gyro.Update(Vec(0.0, 0.0, 1.0), Vec(0.0, 0.0, 1.0), dt);
		}
		const Quaternion<double> error = gyro.Attitude() * RotationZ(10.0).Conjugate();
		VHAL_CHECK(ErrorAngle(error) < 1e-5);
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

	// An infinite accelerometer is not a sample either: the whole update is skipped, the gyro included, and the attitude is kept.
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

	// An infinite magnetometer skips the field term only: the result is the one with a zero field, where the term is skipped too.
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

	// The refusals of beta.
	{
		Imu imu;
		VHAL_CHECK_EQ(imu.SetBeta(-0.1), ResultStatus::invalidParameter);
		VHAL_CHECK_EQ(imu.SetBeta(std::numeric_limits<double>::quiet_NaN()), ResultStatus::outOfRange);
		VHAL_CHECK_EQ(imu.SetBeta(std::numeric_limits<double>::infinity()), ResultStatus::outOfRange);
		VHAL_CHECK_NEAR(imu.Beta(), 0.1, 0.0);
		VHAL_CHECK_EQ(imu.SetBeta(0.0), ResultStatus::ok);
		VHAL_CHECK_NEAR(imu.Beta(), 0.0, 0.0);
	}

	// The same tilt run in float.
	{
		using Single = Estimation::Madgwick<+[] {
			return Estimation::MadgwickBuilder<float>().Beta(0.1f);
		}>;

		Single single;
		single.Reset(Quaternion<float>::FromAxisAngle(ColumnVector<3, float>{{ 1.0f, 0.0f, 0.0f }}, 0.5f));
		for (int k = 0; k < 10000; ++k) {
			single.Update(ColumnVector<3, float>{{ 0.0f, 0.0f, 0.0f }}, ColumnVector<3, float>{{ 0.0f, 0.0f, 1.0f }}, 1e-3f);
		}
		VHAL_CHECK(ErrorAngle(single.Attitude()) < 2e-3);
	}

	return VhalCheck::Finish("TestMadgwick");
}
