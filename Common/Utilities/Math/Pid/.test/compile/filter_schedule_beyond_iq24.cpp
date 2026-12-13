// expect: PID: DerivativeFilter gain Kd N / (1 + N Ts) is beyond the range of the number type
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>

using Bad = Pid::Controller<+[] {
	return Pid::Builder<iq24>()
		.GainSchedule(Pid::Table<float, 1>{{
			{0.0f, 1.0f, 1.0f, 3.0f}
		}})
		.DerivativeFilter(50.0f)
		.FixedRate(1000);
}>;

Bad bad;
