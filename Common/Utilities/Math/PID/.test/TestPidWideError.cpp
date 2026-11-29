#include <Utilities/Math/PID/Controller.h>
#include <VhalCheck.h>


// The error reference - feedback is formed wide, so an IQ difference of two in-range values beyond the range of the type is not
// saturated before the terms are formed (R2). Bounds, fixed before the run.
//
// (1) IQ<24, 64>, proportional gain 0.5, reference 100, feedback -50. The error is 150, beyond the range +-128 of the type, though
// both operands are in range. The output is 0.5 x 150 = 75. Every value is exact in binary (100, -50, 0.5, 75), so the bound is 1e-6
// (an IQ<24> LSB is 6e-8: 1e-6 is 16 LSB). A difference saturated to the range would give 0.5 x 127.99999994 = 63.99999997, 11 away.
// (2) The same with the operands swapped in sign (reference -50, feedback 100): the error is -150 and the output -75, bound 1e-6.
// (3) Float: the same as (1), exact, bound 1e-6.
// (4) The output saturates once at its limit: gain 2, OutputLimits(-100, 100), error 150 gives 100, bound 1e-6.
namespace {


constexpr double bound = 1e-6;


double IqValue(const IQ<24, 64>& value) {
	return static_cast<double>(value.raw) / static_cast<double>(IQ<24, 64>::one);
}


}


int main() {
	using IqPid = PID::Controller<+[] {
		return PID::Builder<IQ<24, 64>>().Proportional(0.5f).FixedRate(1000);
	}>;
	IqPid positive;
	positive.SetReference(IQ<24, 64>::FromFloat(100.0f)).SetFeedback(IQ<24, 64>::FromFloat(-50.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(positive.Get()), 75.0, bound);

	IqPid negative;
	negative.SetReference(IQ<24, 64>::FromFloat(-50.0f)).SetFeedback(IQ<24, 64>::FromFloat(100.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(negative.Get()), -75.0, bound);

	using FloatPid = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(0.5f).FixedRate(1000);
	}>;
	FloatPid floating;
	floating.SetReference(100.0f).SetFeedback(-50.0f).Resolve();
	VHAL_CHECK_NEAR(floating.Get(), 75.0f, bound);

	using LimitedPid = PID::Controller<+[] {
		return PID::Builder<IQ<24, 64>>().Proportional(2.0f).OutputLimits(-100.0f, 100.0f).FixedRate(1000);
	}>;
	LimitedPid limited;
	limited.SetReference(IQ<24, 64>::FromFloat(100.0f)).SetFeedback(IQ<24, 64>::FromFloat(-50.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(limited.Get()), 100.0, bound);

	return VhalCheck::Finish("TestPidWideError");
}
