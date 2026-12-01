// expect: Cogging: the learning gain must be in (0, 1]
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


// A learning gain of zero never moves a cell, and a gain above one overshoots: the configuration is refused.
using Rejected = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(12).Table().Learning(0.0f, 0.5f);
}>;

Rejected rejected;
