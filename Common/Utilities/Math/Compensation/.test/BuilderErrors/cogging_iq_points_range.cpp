// expect: Cogging: Points must fit the number type
#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/IQMath/IQ.h>


// The angle of a point is turns times the count, which must stay inside IQ<20>'s range of 2048: 4096 points are refused.
using Rejected = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<IQ<20>>().Points(4096).Table();
}>;

Rejected rejected;
