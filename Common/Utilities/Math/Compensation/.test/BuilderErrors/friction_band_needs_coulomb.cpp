// expect: Friction: Band needs Coulomb or Stribeck
#include <Utilities/Math/Compensation/Friction/Friction.h>


// A band smooths the sign term; with only a viscous term there is no sign term to smooth, so the band is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Viscous(0.1f).Band(1.0f);
}>;

Rejected rejected;
