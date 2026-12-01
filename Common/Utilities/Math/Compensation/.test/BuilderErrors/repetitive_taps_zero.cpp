// expect: Repetitive: QFilter taps must be positive
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// A filter with no taps has no output.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(200).QFilter(0).Learning(0.5f);
}>;

Rejected rejected;
