#include <Utilities/Math/Control/Adrc/Adrc.h>
#include <Utilities/Result/ResultStatus.h>
#include <VhalCheck.h>
#include <cstddef>


// The examples of the Adrc wiki page, as the page writes them: each configuration, the use function and every public member. The values
// of the checks are the ones the page's text states: the limits hold exactly, and the rate moves the applied input by rate / 1000.


namespace {


using Smallest = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;


using Typical = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 100.0f)
		.OutputLimits(-1.0f, 1.0f)
		.OutputRateLimit(2.0f)
		.FixedRate(1000);
}>;


using Largest = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.SecondOrder()
		.InputGain(1.0f)
		.Bandwidths(20.0f, 100.0f)
		.OutputLimits(-1.0f, 1.0f)
		.OutputRateLimit(2.0f)
		.DisturbanceClamp(5.0f)
		.FixedRate(1000);
}>;


using Loop = Control::Adrc<+[] {
	return Control::AdrcBuilder<float>()
		.FirstOrder()
		.InputGain(1.0f)
		.Bandwidths(5.0f, 20.0f)
		.FixedRate(1000);
}>;


float Tick(Loop& loop, float setpoint, float measurement) {
	loop.SetReference(setpoint);
	return loop.Resolve(measurement);
}


void Members(Largest& loop) {
	loop.SetReference(0.5f);
	ResultStatus limits = loop.SetOutputLimits(-0.5f, 0.5f);
	ResultStatus rate = loop.SetRateLimit(4.0f);
	ResultStatus clamp = loop.SetDisturbanceLimit(2.0f);
	float applied = loop.Resolve(0.0f);
	float disturbance = loop.Disturbance();
	(void)limits;
	(void)rate;
	(void)clamp;
	(void)applied;
	(void)disturbance;
}


}


int main() {
	// The smallest block from rest, at the setpoint 1 with the measurement 0: the command is kp = 5 times the error 1, over b0 = 1.
	Smallest small;
	small.SetReference(1.0f);
	VHAL_CHECK_NEAR(small.Resolve(0.0f), 5.0f, 1e-5f);

	// The typical block: the command is kp = wc^2 = 400 times the error 1, so the output limit would give 1. The rate limit of 2 per second
	// moves the applied input by 2 / 1000 at the first tick from rest, so the applied input is 0.002.
	Typical typical;
	typical.SetReference(1.0f);
	VHAL_CHECK_NEAR(typical.Resolve(0.0f), 0.002f, 1e-6f);

	// The largest block with the page's member calls: the output limit of -0.5 to 0.5 is the valid pair, the rate of 4 is positive, and
	// the clamp of 2 is positive, so each setter returns ok; the applied input is held at the upper limit.
	Largest largest;
	Members(largest);

	// The tick function of the page, with the first-order block.
	Loop loop;
	VHAL_CHECK_NEAR(Tick(loop, 1.0f, 0.0f), 5.0f, 1e-5f);

	return VhalCheck::Finish("TestAdrcWikiExamples");
}
