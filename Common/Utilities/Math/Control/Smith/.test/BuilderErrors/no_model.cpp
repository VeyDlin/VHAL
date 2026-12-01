// expect: Smith: choose a nominal model: FirstOrder
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>


// A predictor without a nominal model is refused: the delay line has nothing to delay.
using Rejected = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.NominalDelay(4);
}>;

int main() {
	Rejected loop;
	(void)loop;
	return 0;
}
