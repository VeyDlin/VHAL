// expect: out of range of the number type
#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/Motion/SCurveProfile.h>


// An acceleration of 12 squares to 144, beyond the range 128 of IQ<24>: the planning of the S-curve is in IQ<24>, so the builder is refused.
using Move = Motion::SCurveProfile<+[] {
	return Motion::ProfileBuilder<IQ<24>>().Velocity(IQ<24>(2.0f)).Acceleration(IQ<24>(12.0f)).Jerk(IQ<24>(20.0f));
}>;


Move move;
