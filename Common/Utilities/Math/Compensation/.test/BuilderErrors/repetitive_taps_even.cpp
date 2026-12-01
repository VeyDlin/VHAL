// expect: Repetitive: QFilter taps must be odd
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// An even window has no centre sample, so the zero-phase form of Q does not exist.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(200).QFilter(4).Learning(0.5f);
}>;

Rejected rejected;
