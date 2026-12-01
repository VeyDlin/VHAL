// expect: Repetitive: Learning gain must be above zero and at most one
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// A gain above one overshoots the error it corrects: the update subtracts more than the error, so the correction changes sign from
// period to period. The gain range (0, 1] is the one the block keeps without overshoot, so the gain is refused above one.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(200).QFilter(1).Learning(1.5f);
}>;

Rejected rejected;
