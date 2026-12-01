#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the LuGre module of the friction compensation. The model is Canudas de Wit, Olsson, Astrom and Lischinsky (IEEE TAC
// 40(3), 1995, Eqs. (1) and (3)) and Olsson's thesis (1996, Eqs. (3.1) and (3.2), printed p. 46 and 47):
//
//   dz/dt = v - sigma0 |v| z / F(v),        tau = sigma0 z + sigma1 dz/dt + Fv v,
//
// with F(v) = Fc + (Fs - Fc) exp(-|v / vs|^2) the Stribeck curve of the block (thesis Eq. (2.7), delta = 2).
//
// The parameters are the thesis Table 3.1 set, named as such (printed p. 59): Fc = 1, Fs = 2, vs = 0.01, Fv = 0.4, sigma0 = 10^5,
// sigma1 = 2 sqrt(10^5). The TAC95 Table I values are not mixed in. The float constants of the block are used by the reference too,
// so the comparison is not affected by the rounding of the decimal values.
//
// At a constant speed v the equation is linear in z, with equilibrium z* = v / a and rate a = sigma0 |v| / F(v). Its solution from z0 is
// z(t) = z* + (z0 - z*) e^(-a t), which the block must reproduce: the block steps the solution exactly over one tick at the held speed,
// so the closed form is the reference of each tick. The reference is in double.
//
// Bound, derived before the run. The torque is sigma0 z + sigma1 (v - a z) + Fv v. The largest terms are sigma0 z (2 N m at most, since
// |z| = F_S / sigma0 is 2e-5 turn, so sigma0 |z| = F_S = 2 N m) and sigma1 (v - a z) (at most 632 times 1 turn/s). Each float operation contributes a
// relative rounding of u = 2^-24 (6e-8), about eight of them touch a term of size 632, and the exponential's 1e-6 relative error is
// multiplied by e^(-a h), which is at most e^(-0.05) in the transient and zero after the switch. So the error is at most about
// 632 * 8 * 6e-8 = 3e-4 N m; the checks allow 3e-4 N m, which is the bound written here before the run.
namespace {


constexpr float sigma0F = 1.0e5f;
constexpr float sigma1F = 632.46f;
constexpr float viscousF = 0.4f;
constexpr float coulombF = 1.0f;
constexpr float staticF = 2.0f;
constexpr float stribeckSpeedF = 0.01f;
constexpr double tickSeconds = 0.001;
constexpr double bound = 3.0e-4;


using Lugre = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Viscous(0.4f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, 632.46f)
		.FixedRate(1000);
}>;


// The Stribeck curve in double at the speed v, with the block's float constants.
double StribeckAt(double speed) {
	const double ratio = std::fabs(speed) / static_cast<double>(stribeckSpeedF);

	return static_cast<double>(coulombF) + (static_cast<double>(staticF) - static_cast<double>(coulombF)) * std::exp(-ratio * ratio);
}


// The bristle after seconds at a constant speed from z0, in turns: z* + (z0 - z*) e^(-a t), with z* = sign(v) F(v) / sigma0.
double BristleAt(double speed, double z0, double seconds) {
	const double sigma0 = static_cast<double>(sigma0F);
	const double force = StribeckAt(speed);
	const double equilibrium = (speed < 0.0 ? -1.0 : 1.0) * force / sigma0;
	const double rate = sigma0 * std::fabs(speed) / force;

	return equilibrium + (z0 - equilibrium) * std::exp(-rate * seconds);
}


// The friction torque at a constant speed v with the bristle z, in double: sigma0 z + sigma1 (v - a z) + Fv v.
double TorqueAt(double speed, double bristle) {
	const double sigma0 = static_cast<double>(sigma0F);
	const double sigma1 = static_cast<double>(sigma1F);
	const double rate = sigma0 * std::fabs(speed) / StribeckAt(speed);

	return sigma0 * bristle + sigma1 * (speed - rate * bristle) + static_cast<double>(viscousF) * speed;
}


bool Near(double value, double expected, double tolerance) {
	return std::fabs(value - expected) <= tolerance;
}


}


int main() {
	// A transient from rest at 0.001 turns/s (rate about 50 per second, so the tick is about 0.05 of the time constant): forty ticks
	// from z = 0, each compared with the closed form at its time.
	{
		Lugre friction;
		const float speed = 0.001f;

		for (int tick = 1; tick <= 40; ++tick) {
			const double seconds = static_cast<double>(tick) * tickSeconds;
			const double expected = TorqueAt(static_cast<double>(speed), BristleAt(static_cast<double>(speed), 0.0, seconds));

			VHAL_CHECK(Near(static_cast<double>(friction.Compensate(speed)), expected, bound));
		}
	}

	// A stiff case and a reversal: ten ticks at +0.5 turns/s, where the rate is 5e4 per second (a tick is 50 time constants, so an
	// explicit step would diverge), then ten ticks at -0.5 turns/s from the bristle the first segment ends with. Each segment holds the
	// speed, so its closed form is exact.
	{
		Lugre friction;
		const float forward = 0.5f;
		const float reverse = -0.5f;

		for (int tick = 1; tick <= 10; ++tick) {
			const double seconds = static_cast<double>(tick) * tickSeconds;
			const double expected = TorqueAt(static_cast<double>(forward), BristleAt(static_cast<double>(forward), 0.0, seconds));

			VHAL_CHECK(Near(static_cast<double>(friction.Compensate(forward)), expected, bound));
		}

		const double start = BristleAt(static_cast<double>(forward), 0.0, 10.0 * tickSeconds);

		for (int tick = 1; tick <= 10; ++tick) {
			const double seconds = static_cast<double>(tick) * tickSeconds;
			const double expected = TorqueAt(static_cast<double>(reverse), BristleAt(static_cast<double>(reverse), start, seconds));

			VHAL_CHECK(Near(static_cast<double>(friction.Compensate(reverse)), expected, bound));
		}
	}

	// At rest from rest the bristle is zero and so is the torque: the rate is zero at zero speed, and the bristle does not move.
	{
		Lugre friction;

		VHAL_CHECK(Near(static_cast<double>(friction.Compensate(0.0f)), 0.0, 0.0));
	}

	// A NaN speed (a failed sensor) sets the bristle to NaN, and the state keeps it. Reset clears the bristle, so the block then matches
	// the closed form of one tick from rest again.
	{
		Lugre friction;
		const float speed = 0.001f;

		static_cast<void>(friction.Compensate(std::numeric_limits<float>::quiet_NaN()));
		friction.Reset();

		const double expected = TorqueAt(static_cast<double>(speed), BristleAt(static_cast<double>(speed), 0.0, tickSeconds));

		VHAL_CHECK(Near(static_cast<double>(friction.Compensate(speed)), expected, bound));
	}

	return VhalCheck::Finish("TestLuGre");
}
