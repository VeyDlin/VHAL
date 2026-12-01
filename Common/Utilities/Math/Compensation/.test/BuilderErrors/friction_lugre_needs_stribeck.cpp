// expect: Friction: LuGre needs Coulomb and Stribeck
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The LuGre rate is the Stribeck curve over the speed, so a LuGre module without a Stribeck curve is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(1.0f).LuGre(1.0e5f, 632.4555f).FixedRate(1000);
}>;

Rejected rejected;
