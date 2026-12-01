// expect: Cogging: the learning run speed must be positive
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


// A learning run at zero speed never sweeps the table: the configuration is refused.
using Rejected = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(12).Table().Learning(0.5, 0.0);
}>;

Rejected rejected;
