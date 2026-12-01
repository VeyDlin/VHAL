// expect: Friction: Stribeck needs Coulomb
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The Stribeck curve is the Coulomb torque plus the excess of the static torque: without a Coulomb torque it has no base.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Viscous(0.002f).Stribeck(0.015f, 1.0f, 2);
}>;

Rejected rejected;
