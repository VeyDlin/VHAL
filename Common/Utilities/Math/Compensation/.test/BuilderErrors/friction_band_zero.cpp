// expect: Friction: Band must be positive
#include <Utilities/Math/Compensation/Friction/Friction.h>


// A zero band is the plain sign, which is configured by giving no band at all; a zero width is refused.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>().Coulomb(0.2f).Band(0.0f);
}>;

Rejected rejected;
