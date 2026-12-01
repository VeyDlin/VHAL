#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Models/Friction.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the friction torque: the viscous and Coulomb terms against their equation, the sign of the Coulomb term, and zero
// at standstill. The checks are exact for the sums of the terms, to the rounding of the float arithmetic.


namespace {


template<std::floating_point T>
bool Near(T value, T expected) {
	return std::fabs(value - expected) < static_cast<T>(1.0e-6);
}


// The friction functions take floating point. The viscous product b w is an IQ multiplication that saturates with no refusal, so an
// IQ speed or coefficient is not a valid argument: the functions are not callable with IQ.
template<typename T>
concept CallableWithFriction = requires(T value) {
	Models::ViscousTorque(value, value);
	Models::CoulombTorque(value, value);
	Models::FrictionTorque(value, value, value);
};


static_assert(CallableWithFriction<float>);
static_assert(CallableWithFriction<double>);
static_assert(!CallableWithFriction<iq24>);


}


int main() {
	VHAL_CHECK(Near<float>(Models::FrictionTorque<float>(0.5f, 0.2f, 3.0f), 1.7f));
	VHAL_CHECK(Near<float>(Models::FrictionTorque<float>(0.5f, 0.2f, -3.0f), -1.7f));
	VHAL_CHECK(Near<double>(Models::FrictionTorque<double>(0.5, 0.2, 3.0), 1.7));
	VHAL_CHECK(Near<double>(Models::FrictionTorque<double>(0.5, 0.2, -3.0), -1.7));

	// No Coulomb term: the viscous term alone, the term the TwoMassShaft uses.
	VHAL_CHECK(Near<double>(Models::FrictionTorque<double>(0.25, 0.0, -4.0), -1.0));

	// At standstill the Coulomb term is zero, so there is no stiction.
	VHAL_CHECK(Models::FrictionTorque<double>(0.5, 0.2, 0.0) == 0.0);

	// The two terms are the parts of the sum, and each has its own sign rule.
	VHAL_CHECK(Near<float>(Models::ViscousTorque<float>(0.5f, 3.0f), 1.5f));
	VHAL_CHECK(Near<double>(Models::ViscousTorque<double>(0.5, -3.0), -1.5));
	VHAL_CHECK(Near<float>(Models::CoulombTorque<float>(0.2f, -3.0f), -0.2f));
	VHAL_CHECK(Near<double>(Models::CoulombTorque<double>(0.2, 3.0), 0.2));
	VHAL_CHECK(Models::CoulombTorque<double>(0.2, 0.0) == 0.0);
	VHAL_CHECK(Models::FrictionTorque<double>(0.5, 0.2, -3.0) == Models::ViscousTorque<double>(0.5, -3.0) + Models::CoulombTorque<double>(0.2, -3.0));

	// The smoothed sign: the plain sign outside the band, the line v / band inside it, and equal to the sign at the band's edges.
	VHAL_CHECK(Near<double>(Models::SmoothSign<double>(2.0, 1.0), 1.0));
	VHAL_CHECK(Near<double>(Models::SmoothSign<double>(-2.0, 1.0), -1.0));
	VHAL_CHECK(Near<double>(Models::SmoothSign<double>(0.25, 1.0), 0.25));
	VHAL_CHECK(Near<double>(Models::SmoothSign<double>(-0.5, 2.0), -0.25));
	VHAL_CHECK(Near<double>(Models::SmoothSign<double>(1.0, 1.0), 1.0));
	VHAL_CHECK(Near<double>(Models::SmoothSign<double>(-1.0, 1.0), -1.0));
	VHAL_CHECK(Models::SmoothSign<double>(0.0, 1.0) == 0.0);

	// A band of zero, or a negative one, is the plain sign: the plant's own form.
	VHAL_CHECK(Models::SmoothSign<double>(0.25, 0.0) == 1.0);
	VHAL_CHECK(Models::SmoothSign<double>(-0.25, 0.0) == -1.0);
	VHAL_CHECK(Models::SmoothSign<double>(0.0, 0.0) == 0.0);
	VHAL_CHECK(Models::SmoothSign<double>(-0.25, -1.0) == -1.0);

	// The static torque: the viscous term plus the Coulomb term times the smoothed sign.
	VHAL_CHECK(Near<double>(Models::StaticTorque<double>(0.5, 0.2, 0.5, 1.0), 0.35));
	VHAL_CHECK(Near<double>(Models::StaticTorque<double>(0.5, 0.2, -3.0, 1.0), -1.7));

	// Band zero gives the plant's friction torque exactly.
	VHAL_CHECK(Models::StaticTorque<double>(0.5, 0.2, -3.0, 0.0) == Models::FrictionTorque<double>(0.5, 0.2, -3.0));

	// Inside the band the compensation differs from the plant by coulomb times (sign - smoothed sign): at v = 0.5 with band 1 that is
	// 0.2 * (1 - 0.5) = 0.1, and the plant's term is 0.2.
	VHAL_CHECK(Near<double>(Models::StaticTorque<double>(0.0, 0.2, 0.5, 1.0) - Models::FrictionTorque<double>(0.0, 0.2, 0.5), -0.1));

	return VhalCheck::Finish("TestFriction");
}
