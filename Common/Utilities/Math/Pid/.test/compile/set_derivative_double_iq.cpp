// expect: SetDerivative(double)
// one error
#include <Utilities/Math/Pid/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>


// An IQ controller takes a run-time derivative gain as a float: a double is refused at the SetterValue constraint of SetDerivative.
using PidController = Pid::Controller<+[] {
	return Pid::Builder<iq24>().Proportional(1.0f).Derivative(0.1f).FixedRate(1000);
}>;

int main() {
	PidController controller;
	controller.SetDerivative(0.05);
	return 0;
}
