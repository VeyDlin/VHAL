// expect: Friction: Viscous must not be negative
#include <Utilities/Math/Compensation/Friction/Friction.h>


// A viscous coefficient below zero would add energy to the shaft: the configuration is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f).Viscous(-0.1f);
}>;

Rejected rejected;
