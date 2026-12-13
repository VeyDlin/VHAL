#include <Utilities/Math/Pid/Controller.h>
#include <VhalCheck.h>
#include <cstdint>


// The error reference - feedback is formed wide, so an IQ difference of two in-range values beyond the range of the type is not
// saturated before the terms are formed (R2). Bounds, fixed before the run.
//
// (1) IQ<24, 64>, proportional gain 0.5, reference 100, feedback -50. The error is 150, beyond the range +-128 of the type, though
// both operands are in range. The output is 0.5 x 150 = 75. Every value is exact in binary (100, -50, 0.5, 75), so the arithmetic is exact
// and the bound is exactBound = 3e-8, below one IQ<24> LSB (6e-8). A difference saturated to the range would give 0.5 x 127.99999994 =
// 63.99999997, 11 away.
// (2) The same with the operands swapped in sign (reference -50, feedback 100): the error is -150 and the output -75, bound 1e-6.
// (3) Float: the same as (1), exact, bound 1e-6.
// (4) The output saturates once at its limit: gain 2, OutputLimits(-100, 100), error 150 gives 100, bound 1e-6.
//
// (5) to (12): the terms of an error and a change beyond the range, IQ<24, 64>. Every expected value below is a multiple of 2^-8 and
// the arithmetic is exact, so the bound is exactBound = 3e-8, below one LSB (5.96e-8): a rounding of one LSB fails. A change beyond
// 2^32 raw (256 units of iq24, the clamp of the former wide product) is in (7), (9), (10) and (11); the others are beyond the range
// of the type only.
namespace {


constexpr double bound = 1e-6;
constexpr double exactBound = 3e-8;


double IqValue(const IQ<24, 64>& value) {
	return static_cast<double>(value.raw) / static_cast<double>(IQ<24, 64>::one);
}


// (5) The integral term of an error beyond the range: Ki = 1 at 1024 Hz, so Ki Ts = 2^-10. The reference is 127 and the feedback -127,
// so the error is 254. The term after one step is 254 / 1024 = 0.248046875. A saturated error would give 127.99999994 / 1024 = 0.1249.
void IntegralBeyondRangeChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Integral(1.0f).FixedRate(1024);
	}>;
	PidController pid;
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 0.248046875, exactBound);
}


// (6) The integrator and GetLastError narrow to the type range (the default integrator limit): Ki Ts = 100 at 1 Hz and the error 254
// give the candidate 25400, beyond the range, so the integrator holds the largest raw value, 2^31 - 1 (127.99999994), and the tracked
// error reads the same largest raw value.
void NarrowedStateChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Integral(100.0f).TrackError().FixedRate(1);
	}>;
	PidController pid;
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_EQ(static_cast<int64_t>(pid.Get().raw), static_cast<int64_t>(INT32_MAX));
	VHAL_CHECK_EQ(static_cast<int64_t>(pid.GetLastError().raw), static_cast<int64_t>(INT32_MAX));
}


// (7) The derivative term on the error, with a change beyond the range and beyond 2^32 raw: Kd = 2^-20 at 1024 Hz, so Kd / Ts = 2^-10.
// The error is 254 (reference 127, feedback -127), then -254 (reference -127, feedback 127): the change is -508. The terms are
// 254 / 1024 = 0.248046875 and -508 / 1024 = -0.49609375. A change clamped to 2^32 - 1 raw would give -256 / 1024 = -0.25.
void DerivativeOnErrorChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Derivative(9.5367431640625e-07f).FixedRate(1024);
	}>;
	PidController pid;
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 0.248046875, exactBound);
	pid.SetReference(IQ<24, 64>::FromFloat(-127.0f)).SetFeedback(IQ<24, 64>::FromFloat(127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), -0.49609375, exactBound);
}


// (8) The derivative term on the measurement: the source is -feedback. The feedback -127 gives the source 127, the change 127 from zero;
// the feedback 127 gives the source -127, the change -254. Kd / Ts = 2^-10: the terms are 127 / 1024 = 0.1240234375 and -0.248046875.
void DerivativeOnMeasurementChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Derivative(9.5367431640625e-07f).DerivativeOnMeasurement().FixedRate(1024);
	}>;
	PidController pid;
	pid.SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 0.1240234375, exactBound);
	pid.SetFeedback(IQ<24, 64>::FromFloat(127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), -0.248046875, exactBound);
}


// (9) The derivative term with the setpoint weight c = 0.5 (b = 0, Kp = 0, so the proportional term is zero): the source is the error
// less (1 - c) reference. Step one: 254 - 63.5 = 190.5, term 190.5 / 1024 = 0.18603515625. Step two: -254 + 63.5 = -190.5, the change
// -381, term -381 / 1024 = -0.3720703125 (the change is beyond 2^32 raw).
void SetpointDerivativeChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Proportional(0.0f).SetpointWeights(0.0f, 0.5f).Derivative(9.5367431640625e-07f).FixedRate(1024);
	}>;
	PidController pid;
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 0.18603515625, exactBound);
	pid.SetReference(IQ<24, 64>::FromFloat(-127.0f)).SetFeedback(IQ<24, 64>::FromFloat(127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), -0.3720703125, exactBound);
}


// (10) The derivative term with the filter: Kd = 2^-8 and N = 128 Hz at 128 Hz, so p = N Ts = 1, the gain Kd N / (1 + p) = 0.25 and the
// feedback 1 / (1 + p) = 0.5. The changes are 254 and -508: the outputs are 0.25 x 254 = 63.5 and 0.25 x (-508) + 0.5 x 63.5 = -95.25.
void FilteredDerivativeChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Derivative(0.00390625f).DerivativeFilter(128.0f).FixedRate(128);
	}>;
	PidController pid;
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 63.5, exactBound);
	pid.SetReference(IQ<24, 64>::FromFloat(-127.0f)).SetFeedback(IQ<24, 64>::FromFloat(127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), -95.25, exactBound);
}


// (11) The velocity form with the errors 254 and -254: Kp = 0.5, Kd = 2^-20 at 1024 Hz (Kd / Ts = 2^-10). The first change is
// 0.5 x 254 + 254 / 1024 = 127.248046875, which is the output (in range). The second change is 0.5 x (-508) + (-762) / 1024 = -254.744140625,
// the second difference -254 - 2 x 254 = -762; the output is 127.248046875 - 254.744140625 = -127.49609375.
void VelocityChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Proportional(0.5f).Derivative(9.5367431640625e-07f).Velocity().FixedRate(1024);
	}>;
	PidController pid;
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 127.248046875, exactBound);
	pid.SetReference(IQ<24, 64>::FromFloat(-127.0f)).SetFeedback(IQ<24, 64>::FromFloat(127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), -127.49609375, exactBound);
}


// (12) Reset clears the derivative's previous source: the error 254 gives the term 254 / 1024 = 0.248046875, and after Reset the same
// error gives the same term (a previous source kept at 254 would give zero).
void ResetPreviousSourceChecks() {
	using PidController = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Derivative(9.5367431640625e-07f).FixedRate(1024);
	}>;
	PidController pid;
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 0.248046875, exactBound);
	pid.Reset();
	pid.SetReference(IQ<24, 64>::FromFloat(127.0f)).SetFeedback(IQ<24, 64>::FromFloat(-127.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(pid.Get()), 0.248046875, exactBound);
}


}


int main() {
	IntegralBeyondRangeChecks();
	NarrowedStateChecks();
	DerivativeOnErrorChecks();
	DerivativeOnMeasurementChecks();
	SetpointDerivativeChecks();
	FilteredDerivativeChecks();
	VelocityChecks();
	ResetPreviousSourceChecks();
	using IqPid = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Proportional(0.5f).FixedRate(1000);
	}>;
	IqPid positive;
	positive.SetReference(IQ<24, 64>::FromFloat(100.0f)).SetFeedback(IQ<24, 64>::FromFloat(-50.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(positive.Get()), 75.0, exactBound);

	IqPid negative;
	negative.SetReference(IQ<24, 64>::FromFloat(-50.0f)).SetFeedback(IQ<24, 64>::FromFloat(100.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(negative.Get()), -75.0, bound);

	using FloatPid = Pid::Controller<+[] {
		return Pid::Builder<float>().Proportional(0.5f).FixedRate(1000);
	}>;
	FloatPid floating;
	floating.SetReference(100.0f).SetFeedback(-50.0f).Resolve();
	VHAL_CHECK_NEAR(floating.Get(), 75.0f, bound);

	using LimitedPid = Pid::Controller<+[] {
		return Pid::Builder<IQ<24, 64>>().Proportional(2.0f).OutputLimits(-100.0f, 100.0f).FixedRate(1000);
	}>;
	LimitedPid limited;
	limited.SetReference(IQ<24, 64>::FromFloat(100.0f)).SetFeedback(IQ<24, 64>::FromFloat(-50.0f)).Resolve();
	VHAL_CHECK_NEAR(IqValue(limited.Get()), 100.0, bound);

	return VhalCheck::Finish("TestPidWideError");
}
