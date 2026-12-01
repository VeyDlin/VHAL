#include <Utilities/Math/Control/SlidingMode/SuperTwisting.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>


// The examples of the super-twisting wiki page, as the page writes them: the tick, and the run-time setter. The checks are the ones the
// page states: a first tick of the rate-limited Largest configuration, and the setter's statuses on both sides of the gain condition.


namespace {


using Loop = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.OutputLimits(-10.0f, 10.0f)
		.OutputRateLimit(100.0f)
		.FixedRate(1000);
}>;


using Retuned = Control::SuperTwisting<+[] {
	return Control::SuperTwistingBuilder<float>()
		.Perturbation(4.0f)
		.FixedRate(1000);
}>;


float Tick(Loop& loop, float error) {
	loop.SetSliding(error);
	return loop.Resolve();
}


ResultStatus Retune(Retuned& loop) {
	return loop.SetGains(4.0f, 14.14f);
}


// The Largest configuration, a first tick at error 4: the command is -k1 * 2 = -8 with k1 = 2 sqrt(4) = 4, inside the limits, and the
// rate limit moves it from zero by 100 / 1000 = 0.1.
void CheckFirstTick() {
	Loop loop;
	VHAL_CHECK_NEAR(Tick(loop, 4.0f), -0.1f, 1e-6f);
}


void CheckRetune() {
	Retuned loop;
	VHAL_CHECK(Retune(loop) == ResultStatus::ok);
	VHAL_CHECK(loop.SetGains(4.0f, 13.86f) == ResultStatus::invalidParameter);
}


}


int main() {
	CheckFirstTick();
	CheckRetune();

	return VhalCheck::Finish("TestSuperTwistingWikiExamples");
}
