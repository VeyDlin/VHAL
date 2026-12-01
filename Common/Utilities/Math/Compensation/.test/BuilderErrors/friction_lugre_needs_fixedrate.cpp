// expect: Friction: LuGre needs FixedRate
#include <Utilities/Math/Compensation/Friction/Friction.h>


// The bristle is a state that is stepped once per tick, so its step needs the tick rate.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(1.0f).Stribeck(2.0f, 0.01f, 2).LuGre(1.0e5f, 632.4555f);
}>;

Rejected rejected;
