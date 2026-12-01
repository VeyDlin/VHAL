// expect: Friction: Stribeck Fs below Coulomb
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The static torque cannot be less than the Coulomb torque: the curve would fall below its own base.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).Stribeck(0.005f, 1.0f, 2);
}>;

Rejected rejected;
