// expect: Friction: FixedRate needs LuGre
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The static friction has no state, so a tick rate has no use without the LuGre module: it is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.01f).FixedRate(1000);
}>;

Rejected rejected;
