// expect: PID: DerivativeFilter gain Kd N / (1 + N Ts) is beyond the range of the number type
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>

using Bad = PID::Controller<+[] {
	return PID::Builder<iq24>()
		.GainSchedule(PID::Table<float, 1>{{
			{0.0f, 1.0f, 1.0f, 3.0f}
		}})
		.DerivativeFilter(50.0f)
		.FixedRate(1000);
}>;

Bad bad;
