// expect: Friction: LuGre sigma0 must be positive
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The bristle stiffness sigma0 multiplies the rate and the torque: a zero stiffness has no bristle, and the rate would be unbounded in
// the reference form, so it is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(1.0f).Stribeck(2.0f, 0.01f, 2).LuGre(0.0f, 632.4555f).FixedRate(1000);
}>;

Rejected rejected;
