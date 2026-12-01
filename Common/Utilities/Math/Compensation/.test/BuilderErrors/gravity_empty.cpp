// expect: Gravity: give a Link
#include <Utilities/Math/Compensation/Gravity/Gravity.h>


// A gravity compensation with no link is refused: an offset alone is a spring, not a link, and the block needs the moment of a link.
using Rejected = Compensation::Gravity<+[] {
	return Compensation::GravityBuilder<float>().Offset(0.2f);
}>;

Rejected rejected;
