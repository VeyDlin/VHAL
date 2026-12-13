// expect: Smith: Integrator needs FirstOrder
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>


using PidController = PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>;

// The integrator is in series with the first-order model, so it cannot be chosen alone. The predictor checks it on the finished
// configuration.
using Rejected = Control::SmithPredictor<PidController, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.Integrator()
		.NominalDelay(4);
}>;

int main() {
	Rejected predictor;
	(void)predictor;
	return 0;
}
