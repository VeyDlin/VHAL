// expect: Cogging: the learning run speed does not fit the number type
#include <Utilities/Math/Compensation/Cogging/Cogging.h>
#include <Utilities/Math/IQMath/IQ.h>


// A run speed of 2500 turns per second does not fit IQ<20>, which holds magnitudes up to 2048: the configuration is refused rather
// than saturating the speed at run time.
using Rejected = Compensation::Cogging<+[] {
	return Compensation::CoggingBuilder<IQ<20>>().Points(12).Table().Learning(0.5, 2500.0);
}>;

Rejected rejected;
