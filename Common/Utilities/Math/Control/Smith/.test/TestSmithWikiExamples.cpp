#include <Utilities/Math/Control/Smith/SmithPredictor.h>
#include <Utilities/Math/PID/Controller.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cmath>
#include <cstddef>


// The examples of the Smith wiki page, as the page writes them: the two configurations, the tick, and the run-time setter. The checks
// are the ones the page states: the setter's statuses, and a tick of a matched loop returns the proportional command of the error.


namespace {


using Smallest = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.NominalDelay(4);
}>;


using Largest = Control::SmithPredictor<PID::Controller<+[] {
	return PID::Builder<float>()
		.Proportional(1.0f)
		.Integral(0.5f)
		.FixedRate(10);
}>, +[] {
	return Control::SmithBuilder<float>()
		.MaxDelay(16)
		.FirstOrder(1.0f, 2.0f)
		.Integrator()
		.NominalDelay(4);
}>;


float Tick(Largest& smith, float reference, float measurement) {
	smith.SetReference(reference);
	return smith.Resolve(measurement);
}


ResultStatus Retune(Smallest& smith, std::size_t steps) {
	return smith.SetNominalDelay(steps);
}


// The first tick of the smallest loop: nothing has been pushed, so the model output and the delayed output are zero, the feedback is
// zero, and the proportional command is the reference (the gain is one).
void CheckSmallestFirstTick() {
	Smallest loop;
	loop.SetReference(0.5f);
	VHAL_CHECK(loop.Resolve(0.0f) == 0.5f);
}


void CheckRetune() {
	Smallest loop;
	VHAL_CHECK(Retune(loop, 6) == ResultStatus::ok);
	VHAL_CHECK(Retune(loop, 0) == ResultStatus::invalidParameter);
	VHAL_CHECK(Retune(loop, 17) == ResultStatus::outOfRange);
}


// The largest loop against a constant measurement of zero: the integrator and the PI keep the command finite for the run.
void CheckLargestTickIsFinite() {
	Largest loop;
	float command = 0.0f;
	for (std::size_t tick = 0; tick < 100; tick++) {
		command = Tick(loop, 1.0f, 0.0f);
		VHAL_CHECK(std::isfinite(command));
	}
}


}


int main() {
	CheckSmallestFirstTick();
	CheckRetune();
	CheckLargestTickIsFinite();

	return VhalCheck::Finish("TestSmithWikiExamples");
}
