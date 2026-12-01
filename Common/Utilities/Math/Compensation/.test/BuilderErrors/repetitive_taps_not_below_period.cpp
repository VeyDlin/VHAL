// expect: Repetitive: QFilter taps must be below the period
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// The window must lie inside one period, so that the delayed samples it reads are already stored.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(5).QFilter(5).Learning(0.5f);
}>;

Rejected rejected;
