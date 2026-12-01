// expect: Repetitive: give QFilter
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// Without the filter Q the memory has no window to average over: the configuration is refused.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().Period(200).Learning(0.5f);
}>;

Rejected rejected;
