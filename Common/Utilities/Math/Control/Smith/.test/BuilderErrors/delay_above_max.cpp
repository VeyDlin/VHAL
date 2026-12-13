// expect: Smith: NominalDelay needs 1 to MaxDelay steps
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>;

// The nominal delay is a line of the buffer's size at most: 17 periods do not fit a buffer of 16. The predictor checks it on the finished
// configuration.
using Rejected = Control::SmithPredictor<PidController, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.NominalDelay(17);
}>;

int main() {
	Rejected predictor;
	(void)predictor;
	return 0;
}
