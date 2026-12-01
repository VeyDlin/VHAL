// expect: Cogging: Points must be at least 3
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


// Two points do not describe a turn: the configuration is refused.
using Rejected = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(2).Table();
}>;

Rejected rejected;
