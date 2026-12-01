// expect: Friction: LuGre has no sign term: remove Band
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The LuGre model has no sign function to smooth: its rate is |v| over the Stribeck curve, which is continuous at zero speed.
// A band would do nothing, so it is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>()
		.Coulomb(1.0f)
		.Stribeck(2.0f, 0.01f, 2)
		.Band(0.001f)
		.LuGre(1.0e5f, 632.4555f)
		.FixedRate(1000);
}>;

Rejected rejected;
