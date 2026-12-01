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

	// The IQ type of the plants: the viscous term 0.5 (-2) and the Coulomb term 0.25 sign(-2) give -1.25, in raw units of 2^-24.
	VHAL_CHECK(Models::FrictionTorque<iq24>(iq24::FromRaw(8388608), iq24::FromRaw(4194304), iq24::FromRaw(-33554432)).raw == -20971520);
	VHAL_CHECK(Models::CoulombTorque<iq24>(iq24::FromRaw(4194304), iq24::FromRaw(-33554432)).raw == -4194304);

	return VhalCheck::Finish("TestFriction");
}
