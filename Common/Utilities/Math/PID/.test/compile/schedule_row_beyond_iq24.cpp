// expect: PID: a schedule row's coefficient Ki Ts or Kd / Ts is beyond the range of the number type
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>

// A row Kd of 0.2 at 1000 Hz is Kd / Ts = 200, beyond the range of iq24 (128).
using Bad = PID::Controller<+[] {
	return PID::Builder<iq24>()
		.GainSchedule(PID::Table<float, 1>{{
			{0.0f, 0.0f, 0.0f, 0.2f}
		}})
		.FixedRate(1000);
}>;

Bad bad;
