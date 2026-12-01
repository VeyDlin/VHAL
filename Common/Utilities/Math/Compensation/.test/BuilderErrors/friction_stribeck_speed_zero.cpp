// expect: Friction: Stribeck speed must be positive
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The Stribeck speed divides the speed: a zero speed is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.015f, 0.0f, 2);
}>;

Rejected rejected;
