// expect: Repetitive: give Learning
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// Without a learning gain the error is never fed back into the period's memory, so the module is refused.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(200).QFilter(1);
}>;

Rejected rejected;
