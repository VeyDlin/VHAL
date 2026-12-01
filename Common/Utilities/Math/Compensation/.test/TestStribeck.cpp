#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <concepts>


// Host tests of the Stribeck curve of the friction compensation. The static model with the Stribeck curve is, as Olsson gives it
// (thesis, Eq. (2.6) and (2.7), printed p. 28, with the static form (3.3) of printed p. 47):
//
//   F(v) = Fc + (Fs - Fc) exp(-|v / vs|^delta),     tau = F(v) s(v) + Fv v
//
// where s(v) is the sign of v (the smoothed sign of the band, which is the plain sign here). Canudas de Wit, Olsson, Astrom and
// Lischinsky (IEEE TAC 40(3), 1995, Eq. (4), printed p. 420) give the same curve with delta = 2. The references below are written from
// that equation in double, at the speeds of the test.
//
// Bounds, derived before the run. A float term of the block is at most Fs = 0.015 N m in magnitude. The chain of the block has at most
// seven float operations (the division, the power as one or two products, the sum, the product with the sign, and the sum of the
// viscous term), each with a relative rounding of 2^-24 (6e-8). The exponential is ConstexprMath::Exponential, whose relative error for
// float over |x| <= 80 is below 1e-6 (its wiki page). So the error is at most about 7 * 6e-8 * 0.015 + 1e-6 * 0.015 = 2.3e-8 N m. The
// checks allow 1e-7 N m, which is more than four times that.
namespace {


using Model = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.015f, 1.0f, 2);
}>;


using ModelExponentOne = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.015f, 1.0f, 1);
}>;


using ModelViscousBand = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(0.01f)
		.Viscous(0.002f)
		.Stribeck(0.015f, 1.0f, 2)
		.Band(0.1f);
}>;


// The reference of the curve in double, with the speed rounded to float first, as the block receives it.
double Curve(double coulomb, double staticTorque, double speed, double stribeckSpeed, double exponent) {
	return coulomb + (staticTorque - coulomb) * std::exp(-std::pow(std::fabs(speed / stribeckSpeed), exponent));
}


bool Near(double value, double expected, double tolerance) {
	return std::fabs(value - expected) <= tolerance;
}


}


int main() {
	// The curve at the Stribeck speed: F(vs) = Fc + (Fs - Fc) e^-1 for delta = 2 (|vs / vs|^2 = 1).
	{
		const float atSpeed = Model().Compensate(1.0f);
		VHAL_CHECK(Near(static_cast<double>(atSpeed), 0.01 + 0.005 * std::exp(-1.0), 1.0e-7));
	}

	// At standstill the curve is Fs, but the sign is zero there, so the torque is zero; the curve itself is Fs at zero speed.
	{
		VHAL_CHECK(Near(static_cast<double>(Model().Compensate(0.0f)), 0.0, 0.0));
	}

	// The sweep against the equation in double, both signs, with delta = 2 (the Gaussian of TAC95 Eq. (4)).
	{
		const float speeds[] = {0.05f, 0.2f, 0.5f, 1.0f, 2.0f, -0.05f, -0.5f, -2.0f};
		Model model;

		for (const float speed : speeds) {
			const double expected = Curve(0.01, 0.015, static_cast<double>(speed), 1.0, 2.0) * (speed < 0.0f ? -1.0 : 1.0);
			VHAL_CHECK(Near(static_cast<double>(model.Compensate(speed)), expected, 1.0e-7));
		}
	}

	// The exponent is a builder value: delta = 1 (which the thesis, printed p. 28, lists with Tustin (1947)) gives a different curve
	// from delta = 2 at the same speed. At v = 2 vs: delta 1 gives e^-2, delta 2 gives e^-4.
	{
		const double one = static_cast<double>(ModelExponentOne().Compensate(2.0f));
		const double two = static_cast<double>(Model().Compensate(2.0f));

		VHAL_CHECK(Near(one, 0.01 + 0.005 * std::exp(-2.0), 1.0e-7));
		VHAL_CHECK(Near(two, 0.01 + 0.005 * std::exp(-4.0), 1.0e-7));
	}

	// The viscous term is added to the curve, and the band smooths the sign inside it: at v = 0.05 with a band of 0.1, the sign is
	// 0.5, and the viscous term is 0.002 times 0.05.
	{
		const double expected = 0.002 * 0.05 + Curve(0.01, 0.015, 0.05, 1.0, 2.0) * 0.5;
		VHAL_CHECK(Near(static_cast<double>(ModelViscousBand().Compensate(0.05f)), expected, 1.0e-7));
	}

	// The refusing setter: a Stribeck torque below the Coulomb torque is invalidParameter, a negative one too, and the old value
	// stays. A valid value is taken.
	{
		Model model;
		VHAL_CHECK(model.SetStribeck(0.005f) == ResultStatus::invalidParameter);
		VHAL_CHECK(model.SetStribeck(-0.02f) == ResultStatus::invalidParameter);
		VHAL_CHECK(Near(static_cast<double>(model.Compensate(1.0f)), 0.01 + 0.005 * std::exp(-1.0), 1.0e-7));

		VHAL_CHECK(model.SetStribeck(0.03f) == ResultStatus::ok);
		VHAL_CHECK(Near(static_cast<double>(model.Compensate(1.0f)), 0.01 + 0.02 * std::exp(-1.0), 1.0e-7));
	}

	return VhalCheck::Finish("TestStribeck");
}
