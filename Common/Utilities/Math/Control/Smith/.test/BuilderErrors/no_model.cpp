// expect: Smith: choose a nominal model: FirstOrder
#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/Pid/Controller.h>


// A predictor without a nominal model is refused: the delay line has nothing to delay.
using Rejected = Control::SmithPredictor<Pid::Controller<+[] {
	return Pid::Builder<float>()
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
