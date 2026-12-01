// expect: Friction: Stribeck exponent must be 1 or 2
#include <Utilities/Math/Compensation/Friction/Friction.h>


// An exponent of zero is not one of the two values the sources use (1 or 2): the configuration is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.015f, 1.0f, 0);
}>;

Rejected rejected;
