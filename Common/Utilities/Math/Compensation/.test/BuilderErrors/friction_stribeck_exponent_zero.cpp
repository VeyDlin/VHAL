// expect: Friction: Stribeck exponent must be positive
#include <Utilities/Math/Compensation/Friction/Friction.h>


// An exponent of zero makes the curve constant at its static value: the configuration is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.015f, 1.0f, 0.0f);
}>;

Rejected rejected;
