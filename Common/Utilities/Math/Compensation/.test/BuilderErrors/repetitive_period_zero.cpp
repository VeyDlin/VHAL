// expect: Repetitive: Period must be positive
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// A period of zero samples has no memory to learn from.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(0).QFilter(1).Learning(0.5f);
}>;

Rejected rejected;
