// expect: SetIntegral(double)
// one error
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>


// An IQ controller takes a run-time integral gain as a float: a double is refused at the requires clause of SetIntegral.
using PidController = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(1.0f).Integral(1.0f).FixedRate(1000);
}>;

int main() {
	PidController controller;
	controller.SetIntegral(0.5);
	return 0;
}
