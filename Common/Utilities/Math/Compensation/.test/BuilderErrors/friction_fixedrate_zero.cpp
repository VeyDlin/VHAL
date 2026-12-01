// expect: Friction: FixedRate must be positive
#include <Utilities/Math/Compensation/Friction/Friction.h>


// A tick rate of zero has no step: the bristle would never move, so the configuration is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Stribeck(2.0f, 0.01f, 2)
		.LuGre(1.0e5f, 632.46f)
		.FixedRate(0);
}>;

Rejected rejected;
