// expect: CheckDerivative(double)
// one error
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Math/IQMath/IQ.h>


// The check of a run-time derivative gain takes the same types as the setter: a double is refused at the SetterValue constraint of CheckDerivative.
using PidController = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(1.0f).Derivative(0.1f).FixedRate(1000);
}>;

int main() {
	PidController controller;
	(void)controller.CheckDerivative(0.05);
	return 0;
}
