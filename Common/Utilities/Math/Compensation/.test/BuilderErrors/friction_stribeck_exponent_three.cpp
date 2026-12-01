// expect: Friction: Stribeck exponent must be 1 or 2
#include <Utilities/Math/Compensation/Friction/Friction.h>


// An exponent of three has no power by multiplication in the model (the Stribeck power is one or two products): the configuration
// is refused, so the block never reaches the C library's power.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.015f, 1.0f, 3);
}>;

Rejected rejected;
