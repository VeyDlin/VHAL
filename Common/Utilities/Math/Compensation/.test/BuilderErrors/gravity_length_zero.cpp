// expect: Gravity: the link length must be positive
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


// A link with no length has no lever arm, so no moment: the configuration is refused.
using Rejected = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.5f, 0.0f);
}>;

Rejected rejected;
