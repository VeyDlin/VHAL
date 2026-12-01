// expect: Friction: Coulomb must not be negative
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The Coulomb torque is a magnitude; the sign comes from the speed. A negative torque is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(-0.1f);
}>;

Rejected rejected;
