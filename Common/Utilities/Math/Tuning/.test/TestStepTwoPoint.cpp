#include <VHAL.h>
#include <Utilities/Math/Tuning/Model/StepTwoPoint.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the two-point step identification. The response is the first-order plus delay step K (1 - exp(-(t - theta) / T)) with
// K = 2, T = 1, theta = T / 2 and a unit step, sampled from the instant of the step (sample k is at t = k Ts).
//
// Source of the method: the 28.3 % and 63.2 % levels, T = 1.5 (t63 - t28) and tau = t63 - T, eqs. (9) and (10) of Vassiljeva,
// ISS0080 Automation and Process Control, Lecture 5 (2015), section 1.4, "Two-Point Method". The K of the test is the gain of eq. (8).
//
// Bounds, derived before the run (T = 1, so all bounds are in units of T):
//   x28 = -ln(1 - 0.283) = 0.332679 and x63 = -ln(1 - 0.632) = 0.999672, so the exact factor is 1 / (x63 - x28) = 1.499266, and
//   the rounding of the factor to 1.5 gives a relative error of 4.89e-4 in tau.
//   Linear interpolation between samples: a crossing is at most Ts^2 / 8 times |y''| / |y'| = Ts^2 / (8 T) late or early (the ratio
//   is 1 / T at every t of this response, and the response is smooth after theta, which is sample-aligned in both tests).
//   Float rounding of a sample is at most 2^-24 times 2, about 1.2e-7 of an absolute value, and it moves a crossing by less than 1e-6.
//   Tau error: |tau - 1| <= 4.89e-4 + 1.5 * 2 * Ts^2 / 8 + 1e-6.
//   Dead time: theta_est - 0.5 = dt63 + (x63 - 1) - (tau error), so |theta error| <= Ts^2 / 8 + 3.28e-4 + tau bound + 1e-6.
//   Gain: the tail mean misses the asymptote by at most K e^{-13.5} = 2.8e-6 (the tail starts at t = 14), so |gain error| <= 1e-5 K.
//
// Test 1 (Ts = 0.01, 1500 samples, tail 100): tau within 5.3e-4, dead time within 8.7e-4, gain within 2e-5.
// Test 2 (Ts = 0.1, 150 samples, tail 10):    tau within 4.3e-3, dead time within 5.9e-3, gain within 2e-5.


namespace {


constexpr uint32 fineSamples = 1500;
constexpr uint32 coarseSamples = 150;


// The sampled response of the test: zero before the dead time, then K (1 - exp(-(t - theta) / T)).
template<std::floating_point T>
T Response(double time) {
	const double theta = 0.5;
	if (time < theta) {
		return T(0);
	}
	return static_cast<T>(2.0 * (1.0 - std::exp(-(time - theta))));
}


template<auto Make>
void Feed(Tuning::StepTwoPoint<Make>& identifier, double period, uint32 count) {
	using Real = typename Tuning::StepTwoPoint<Make>::Real;
	for (uint32 index = 0; index < count; ++index) {
		identifier.Push(Response<Real>(static_cast<double>(index) * period));
	}
}


void CheckFineFloat() {
	using Identifier = Tuning::StepTwoPoint<+[] {
		return Tuning::StepTwoPointBuilder<float>()
			.Step(1.0f)
			.FixedRate(100.0f)
			.Samples(fineSamples)
			.Tail(100);
	}>;

	Identifier identifier;
	Feed(identifier, 0.01, fineSamples);
	VHAL_CHECK(identifier.State() == Tuning::StepTwoPointState::done);

	Tuning::Fopdt<float> model = identifier.Model();
	VHAL_CHECK_NEAR(model.gain, 2.0, 2e-5);
	VHAL_CHECK_NEAR(model.timeConstant, 1.0, 5.3e-4);
	VHAL_CHECK_NEAR(model.deadTime, 0.5, 8.7e-4);
}


void CheckCoarseFloat() {
	using Identifier = Tuning::StepTwoPoint<+[] {
		return Tuning::StepTwoPointBuilder<float>()
			.Step(1.0f)
			.FixedRate(10.0f)
			.Samples(coarseSamples)
			.Tail(10);
	}>;

	Identifier identifier;
	Feed(identifier, 0.1, coarseSamples);
	VHAL_CHECK(identifier.State() == Tuning::StepTwoPointState::done);

	Tuning::Fopdt<float> model = identifier.Model();
	VHAL_CHECK_NEAR(model.gain, 2.0, 2e-5);
	VHAL_CHECK_NEAR(model.timeConstant, 1.0, 4.3e-3);
	VHAL_CHECK_NEAR(model.deadTime, 0.5, 5.9e-3);
}


// The model is in seconds over the rate: the same record at half the rate is twice as long in time, so tau and the dead time double.
void CheckRateScales() {
	using Identifier = Tuning::StepTwoPoint<+[] {
		return Tuning::StepTwoPointBuilder<float>()
			.Step(1.0f)
			.FixedRate(5.0f)
			.Samples(coarseSamples)
			.Tail(10);
	}>;

	Identifier identifier;
	Feed(identifier, 0.1, coarseSamples);
	VHAL_CHECK(identifier.State() == Tuning::StepTwoPointState::done);

	Tuning::Fopdt<float> model = identifier.Model();
	VHAL_CHECK_NEAR(model.gain, 2.0, 2e-5);
	VHAL_CHECK_NEAR(model.timeConstant, 2.0, 2.0 * 4.3e-3);
	VHAL_CHECK_NEAR(model.deadTime, 1.0, 2.0 * 5.9e-3);
}


// A first-order response with no dead time has a 63 % time just below three times its 28 % time, so the unclamped dead time is about
// -8.2e-4 (in seconds, with T = 1). The estimate is set to zero, the state is done, and the time constant is still within its bound.
void CheckNegativeDeadTimeClamped() {
	using Identifier = Tuning::StepTwoPoint<+[] {
		return Tuning::StepTwoPointBuilder<double>()
			.Step(1.0)
			.FixedRate(100.0)
			.Samples(fineSamples)
			.Tail(100);
	}>;

	Identifier identifier;
	for (uint32 index = 0; index < fineSamples; ++index) {
		identifier.Push(2.0 * (1.0 - std::exp(-static_cast<double>(index) * 0.01)));
	}
	VHAL_CHECK(identifier.State() == Tuning::StepTwoPointState::done);

	Tuning::Fopdt<double> model = identifier.Model();
	VHAL_CHECK_NEAR(model.gain, 2.0, 2e-5);
	VHAL_CHECK_NEAR(model.timeConstant, 1.0, 5.3e-4);
	VHAL_CHECK(model.deadTime == 0.0);
}


void CheckFineDouble() {
	using Identifier = Tuning::StepTwoPoint<+[] {
		return Tuning::StepTwoPointBuilder<double>()
			.Step(1.0)
			.FixedRate(100.0)
			.Samples(fineSamples)
			.Tail(100);
	}>;

	Identifier identifier;
	Feed(identifier, 0.01, fineSamples);
	VHAL_CHECK(identifier.State() == Tuning::StepTwoPointState::done);

	Tuning::Fopdt<double> model = identifier.Model();
	VHAL_CHECK_NEAR(model.gain, 2.0, 2e-5);
	VHAL_CHECK_NEAR(model.timeConstant, 1.0, 5.3e-4);
	VHAL_CHECK_NEAR(model.deadTime, 0.5, 8.7e-4);
}


// A record that does not move in the step's direction, or that holds a NaN, is invalid, and the state stays invalid.
void CheckInvalid() {
	using Identifier = Tuning::StepTwoPoint<+[] {
		return Tuning::StepTwoPointBuilder<float>()
			.Step(1.0f)
			.FixedRate(10.0f)
			.Samples(coarseSamples)
			.Tail(10);
	}>;

	Identifier flat;
	for (uint32 index = 0; index < coarseSamples; ++index) {
		flat.Push(0.0f);
	}
	VHAL_CHECK(flat.State() == Tuning::StepTwoPointState::invalid);

	Identifier reversed;
	for (uint32 index = 0; index < coarseSamples; ++index) {
		reversed.Push(-Response<float>(static_cast<double>(index) * 0.1));
	}
	VHAL_CHECK(reversed.State() == Tuning::StepTwoPointState::invalid);

	Identifier nan;
	nan.Push(0.0f);
	nan.Push(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(nan.State() == Tuning::StepTwoPointState::invalid);
}


// Samples pushed after the record is complete do not change the model.
void CheckAfterDone() {
	using Identifier = Tuning::StepTwoPoint<+[] {
		return Tuning::StepTwoPointBuilder<float>()
			.Step(1.0f)
			.FixedRate(10.0f)
			.Samples(coarseSamples)
			.Tail(10);
	}>;

	Identifier identifier;
	Feed(identifier, 0.1, coarseSamples);
	const float gainBefore = identifier.Model().gain;
	identifier.Push(100.0f);
	VHAL_CHECK(identifier.State() == Tuning::StepTwoPointState::done);
	VHAL_CHECK_NEAR(identifier.Model().gain, gainBefore, 0.0f);
}


}


int main() {
	CheckFineFloat();
	CheckCoarseFloat();
	CheckRateScales();
	CheckNegativeDeadTimeClamped();
	CheckFineDouble();
	CheckInvalid();
	CheckAfterDone();
	return VhalCheck::Finish("TestStepTwoPoint");
}
