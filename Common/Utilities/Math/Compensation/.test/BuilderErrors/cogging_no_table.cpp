// expect: Cogging: give a Table
#include <Utilities/Math/Compensation/Cogging/Cogging.h>


// A table of points that is never declared with Table() is refused.
using Rejected = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<float>().Points(12);
}>;

Rejected rejected;
