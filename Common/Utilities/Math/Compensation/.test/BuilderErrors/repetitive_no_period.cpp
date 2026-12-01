// expect: Repetitive: give Period
#include <Utilities/Math/Compensation/Repetitive/Repetitive.h>


// Without a period there is no memory to repeat: the configuration is refused.
using Rejected = Compensation::Repetitive<+[] {
	return Compensation::RepetitiveBuilder<float>().QFilter(5).Learning(0.5f);
}>;

Rejected rejected;
