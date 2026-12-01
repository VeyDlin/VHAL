// expect: Friction: give Coulomb or Viscous
#include <Utilities/Math/Compensation/Friction/Friction.h>


// A friction compensation with no term is refused: an empty builder would be a zero block that holds a setter-less state.
using Rejected = Compensation::Friction<+[] {
	return Compensation::FrictionBuilder<float>();
}>;

Rejected rejected;
