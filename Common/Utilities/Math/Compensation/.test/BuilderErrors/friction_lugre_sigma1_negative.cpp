// expect: Friction: LuGre sigma1 must not be negative
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The damping of the bristle, sigma1, below zero would make the bristle grow without a load: the configuration is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, -1.0f)
		.FixedRate(1000);
}>;

Rejected rejected;
