// expect: Gravity: the link mass must be positive
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


// A link with no mass has no moment: the configuration is refused.
using Rejected = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Link(0.0f, 0.1f);
}>;

Rejected rejected;
