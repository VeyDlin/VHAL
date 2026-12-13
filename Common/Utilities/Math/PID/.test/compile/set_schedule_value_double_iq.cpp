// expect: SetScheduleValue(double)
// one error
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>


// An IQ controller takes a run-time schedule value as a float: a double is refused at the SetterValue constraint of SetScheduleValue.
using PidController = PID::Controller<+[] {
	return PID::Builder<iq24>().GainSchedule(PID::Table<float, 2>{ { { 0.0f, 1.0f, 0.0f, 0.0f }, { 10.0f, 2.0f, 0.0f, 0.0f } } })
		.FixedRate(1000);
}>;

int main() {
	PidController controller;
	controller.SetScheduleValue(5.0);
	return 0;
}
