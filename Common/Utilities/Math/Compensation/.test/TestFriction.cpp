#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <concepts>
#include <limits>


// Host tests of the friction compensation: the torque of the static model at a speed in turns per second, the setters' refusals,
// and the setters that the configuration does not have. The unit is the loop's: the speed and the band are in turns per second,
// the viscous coefficient is in N m per turn/s, and the Coulomb torque is in N m. The compensation does not convert to rad/s.


// The bound of the checks, derived before the run. The magnitudes of the checks are at most 1 N m (the largest torques are 0.3 N m), and
// a checked value is at most four float operations from its inputs, each with a rounding of at most half an ulp of its result: 2^-24
// times 1 N m is 6e-8 N m, so the error is at most 4 * 6e-8 = 2.4e-7 N m. The checks allow 3e-7 N m. A double result has a smaller error,
// so the bound holds for it too.
namespace {


constexpr double frictionBound = 3.0e-7;


template<std::floating_point T>
bool Near(T value, T expected) {
	return std::fabs(value - expected) < static_cast<T>(frictionBound);
}


using Coulomb = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f);
}>;

using CoulombViscous = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f).Viscous(0.1f);
}>;

using CoulombBand = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f).Band(0.5f);
}>;

using ViscousDouble = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<double>().Viscous(0.5);
}>;


template<typename F>
concept HasSetCoulomb = requires(F f, float value) {
	f.SetCoulomb(value);
};


template<typename F>
concept HasSetViscous = requires(F f, float value) {
	f.SetViscous(value);
};


template<typename F>
concept HasSetBand = requires(F f, float value) {
	f.SetBand(value);
};


static_assert(HasSetCoulomb<Coulomb>);
static_assert(!HasSetViscous<Coulomb>);
static_assert(!HasSetBand<Coulomb>);
static_assert(HasSetViscous<CoulombViscous>);
static_assert(HasSetBand<CoulombBand>);


}


int main() {
	// Coulomb only: the torque has the sign of the speed, and it is zero at standstill (no stiction).
	Coulomb coulomb;
	VHAL_CHECK(Near<float>(coulomb.Compensate(0.5f), 0.2f));
	VHAL_CHECK(Near<float>(coulomb.Compensate(-0.5f), -0.2f));
	VHAL_CHECK(coulomb.Compensate(0.0f) == 0.0f);

	// Without a band the sign is the plain sign, so a slow speed gives the full Coulomb torque.
	VHAL_CHECK(Near<float>(coulomb.Compensate(0.1f), 0.2f));

	// Viscous: 0.1 N m per turn/s at 1 turn/s is 0.1 N m, plus the Coulomb term. A radian conversion would give 0.828 N m.
	CoulombViscous viscous;
	VHAL_CHECK(Near<float>(viscous.Compensate(1.0f), 0.3f));

	// Band 0.5 turn/s: at 0.1 turn/s the speed is inside the band, so the sign is 0.1 / 0.5 = 0.2 and the torque 0.2 * 0.2 = 0.04 N m.
	CoulombBand band;
	VHAL_CHECK(Near<float>(band.Compensate(0.1f), 0.04f));

	// Outside the band (1 turn/s >= 0.5 turn/s) the sign is the plain sign.
	VHAL_CHECK(Near<float>(band.Compensate(1.0f), 0.2f));

	// The double form: the viscous term alone, 0.5 N m per turn/s at 1 turn/s.
	ViscousDouble viscousDouble;
	VHAL_CHECK(Near<double>(viscousDouble.Compensate(1.0), 0.5));

	// The Coulomb setter takes a new value; a refused value keeps the old one.
	Coulomb setter;
	VHAL_CHECK(setter.SetCoulomb(0.3f) == ResultStatus::ok);
	VHAL_CHECK(Near<float>(setter.Compensate(0.5f), 0.3f));
	VHAL_CHECK(setter.SetCoulomb(-0.1f) == ResultStatus::invalidParameter);
	VHAL_CHECK(setter.SetCoulomb(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter);
	VHAL_CHECK(setter.SetCoulomb(std::numeric_limits<float>::infinity()) == ResultStatus::outOfRange);
	VHAL_CHECK(Near<float>(setter.Compensate(0.5f), 0.3f));

	// The band setter refuses a zero width and keeps the configured one. At width 4 turn/s the speed 0.1 turn/s gives the sign
	// 0.1 / 4 = 0.025 and the torque 0.2 * 0.025 = 0.005 N m.
	CoulombBand bandSetter;
	VHAL_CHECK(bandSetter.SetBand(0.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(bandSetter.SetBand(4.0f) == ResultStatus::ok);
	VHAL_CHECK(Near<float>(bandSetter.Compensate(0.1f), 0.005f));

	// A positive value that the float type rounds to zero (1e-50 is a double below the float subnormal range) is a zero width, so it is
	// invalidParameter like 0.0, and the width stays at 4 turn/s.
	VHAL_CHECK(bandSetter.SetBand(1.0e-50) == ResultStatus::invalidParameter);
	VHAL_CHECK(Near<float>(bandSetter.Compensate(0.1f), 0.005f));

	// The viscous setter changes the viscous term: with a zero coefficient only the Coulomb term is left.
	CoulombViscous viscousSetter;
	VHAL_CHECK(viscousSetter.SetViscous(0.0f) == ResultStatus::ok);
	VHAL_CHECK(Near<float>(viscousSetter.Compensate(1.0f), 0.2f));

	// A double value is taken by a float block as well. It is checked against the range of the float type before the conversion, so a
	// value beyond that range is outOfRange, and the old value stays.
	{
		Coulomb setter;

		VHAL_CHECK(setter.SetCoulomb(0.3) == ResultStatus::ok);
		VHAL_CHECK(setter.SetCoulomb(1.0e300) == ResultStatus::outOfRange);
	}

	// The state is per module: a Coulomb-only compensation holds one float, the Coulomb torque, and a Coulomb compensation with a band
	// holds two floats. The sizes are measured on the host, where float and int are 4 bytes, the same as on every target of the library.
	VHAL_CHECK(sizeof(Coulomb) == 4);
	VHAL_CHECK(sizeof(CoulombViscous) == 8);
	VHAL_CHECK(sizeof(CoulombBand) == 8);

	return VhalCheck::Finish("TestFriction");
}
