#include <Utilities/Math/Compensation/Friction/Friction.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <concepts>
#include <limits>


// Host tests of the friction compensation: the torque of the static model at a speed in turns per second, the setters' refusals,
// and the setters that the configuration does not have. The speed is converted to rad/s, the unit of the equation, as 2 pi times
// the turns; the band is in rad/s too. The expected values are written with the same 2 pi.


namespace {


constexpr float twoPiFloat = 6.283185307179586f;
constexpr double twoPiDouble = 6.283185307179586;


template<std::floating_point T>
bool Near(T value, T expected) {
	return std::fabs(value - expected) < static_cast<T>(1.0e-5);
}


using Coulomb = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f);
}>;

using CoulombViscous = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f).Viscous(0.1f);
}>;

using CoulombBand = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f).Band(2.0f);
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

	// Viscous: 0.1 N m s/rad at 1 turn/s = 2 pi rad/s, plus the Coulomb term.
	CoulombViscous viscous;
	VHAL_CHECK(Near<float>(viscous.Compensate(1.0f), 0.1f * twoPiFloat + 0.2f));

	// Band 2 rad/s: at 0.1 turn/s the speed is 0.2 pi rad/s, inside the band, so the sign is speed / band.
	CoulombBand band;
	VHAL_CHECK(Near<float>(band.Compensate(0.1f), 0.2f * (0.1f * twoPiFloat / 2.0f)));

	// Outside the band (1 turn/s = 2 pi rad/s > 2 rad/s) the sign is the plain sign.
	VHAL_CHECK(Near<float>(band.Compensate(1.0f), 0.2f));

	// The double form: the viscous term alone.
	ViscousDouble viscousDouble;
	VHAL_CHECK(Near<double>(viscousDouble.Compensate(1.0), 0.5 * twoPiDouble));

	// The Coulomb setter takes a new value; a refused value keeps the old one (R1).
	Coulomb setter;
	VHAL_CHECK(setter.SetCoulomb(0.3f) == ResultStatus::ok);
	VHAL_CHECK(Near<float>(setter.Compensate(0.5f), 0.3f));
	VHAL_CHECK(setter.SetCoulomb(-0.1f) == ResultStatus::invalidParameter);
	VHAL_CHECK(setter.SetCoulomb(std::numeric_limits<float>::quiet_NaN()) == ResultStatus::invalidParameter);
	VHAL_CHECK(setter.SetCoulomb(std::numeric_limits<float>::infinity()) == ResultStatus::outOfRange);
	VHAL_CHECK(Near<float>(setter.Compensate(0.5f), 0.3f));

	// The band setter refuses a zero width and keeps the configured one.
	CoulombBand bandSetter;
	VHAL_CHECK(bandSetter.SetBand(0.0f) == ResultStatus::invalidParameter);
	VHAL_CHECK(bandSetter.SetBand(4.0f) == ResultStatus::ok);
	VHAL_CHECK(Near<float>(bandSetter.Compensate(0.1f), 0.2f * (0.1f * twoPiFloat / 4.0f)));

	// The viscous setter changes the viscous term.
	CoulombViscous viscousSetter;
	VHAL_CHECK(viscousSetter.SetViscous(0.0f) == ResultStatus::ok);
	VHAL_CHECK(Near<float>(viscousSetter.Compensate(1.0f), 0.2f));

	return VhalCheck::Finish("TestFriction");
}
