// expect: SetBackCalculation(double)
// one error
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>


// An IQ controller takes a run-time back-calculation gain as a float: a double is refused at the SetterValue constraint of SetBackCalculation.
using PidController = Pid::Controller<+[] {
	return Pid::Builder<iq24>().Proportional(1.0f).Integral(1.0f).BackCalculation(5.0f).OutputLimits(-1.0f, 1.0f).FixedRate(1000);
}>;

int main() {
	PidController controller;
	controller.SetBackCalculation(4.0);
	return 0;
}
