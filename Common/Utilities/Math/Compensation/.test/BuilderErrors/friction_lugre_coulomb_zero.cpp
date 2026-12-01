// expect: Friction: LuGre needs Coulomb above zero
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The rate divides by the Stribeck curve, which is at least the Coulomb torque: a zero Coulomb torque lets the curve reach zero.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.0f).Stribeck(2.0f, 0.01f, 2).LuGre(1.0e5f, 632.4555f).FixedRate(1000);
}>;

Rejected rejected;
