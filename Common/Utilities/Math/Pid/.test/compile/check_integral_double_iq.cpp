// expect: CheckIntegral(double)
// one error
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>


// The check of a run-time integral gain takes the same types as the setter: a double is refused at the SetterValue constraint of CheckIntegral.
using PidController = Pid::Controller<+[] {
	return Pid::Builder<iq24>().Proportional(1.0f).Integral(1.0f).FixedRate(1000);
}>;

int main() {
	PidController controller;
	(void)controller.CheckIntegral(0.5);
	return 0;
}
