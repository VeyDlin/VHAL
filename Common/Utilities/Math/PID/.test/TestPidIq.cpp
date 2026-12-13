#include <Utilities/Math/IQMath/IQ.h>
#include <Utilities/Math/PID/Controller.h>
#include <VhalCheck.h>
#include <cmath>


// Host test of the IQ form of a PI: the iq24 controller follows the float controller on the same inputs.
//
// Bound from the analysis, stated before the run: the inputs are rounded to iq24 (half of 2^-24 each, about 3e-8). The error is within
// 1, so the integral increment Ki e Ts is within 1 * 1 * 0.001, and its rounding (the product, and the sampling time 0.001 as iq24, which
// has a relative error of about 3e-5 there) is about 3e-7 per step. Over 200 steps the integrator accumulates at most 200 * 3e-7, which
// is 6e-5, so the bound is 1e-4 for the output.


namespace {


using FloatPi = PID::Controller<+[] {
	return PID::Builder<float>().Proportional(0.5f).Integral(1.0f).OutputLimits(-10.0f, 10.0f).FixedRate(1000);
}>;

using IqPi = PID::Controller<+[] {
	return PID::Builder<iq24>().Proportional(0.5f).Integral(1.0f).OutputLimits(-10.0f, 10.0f).FixedRate(1000);
}>;


void CheckIqFollowsFloat() {
	FloatPi floatPi;
	IqPi iqPi;

	double largest = 0.0;
	for (int step = 0; step < 200; ++step) {
		float reference = 0.9f * static_cast<float>((step * 37) % 97) / 96.0f - 0.45f;
		float feedback = 0.9f * static_cast<float>((step * 53 + 17) % 89) / 88.0f - 0.45f;

		floatPi.SetReference(reference).SetFeedback(feedback).Resolve();
		iqPi.SetReference(iq24::FromFloat(reference)).SetFeedback(iq24::FromFloat(feedback)).Resolve();

		double difference = std::fabs(static_cast<double>(floatPi.Get()) - static_cast<double>(iqPi.Get().ToFloat()));
		if (difference > largest) {
			largest = difference;
		}
	}

	VHAL_CHECK(largest <= 1e-4);
}


using DoubleFilteredDerivative = PID::Controller<+[] {
	return PID::Builder<double>().Derivative(0.02).DerivativeFilter(5.0f).FixedRate(1000);
}>;

using IqFilteredDerivative = PID::Controller<+[] {
	return PID::Builder<iq24>().Derivative(0.02f).DerivativeFilter(5.0f).FixedRate(1000);
}>;


// Bound from the analysis: each input is rounded to iq24 by about 3e-8, and the derivative divides the difference of two inputs by
// the sampling time 0.001 (a factor of 1000) and multiplies it by Kd = 0.02, so one rounding gives 6e-7. The filter multiplies the
// difference of its input and output by N = 5, so a step's error is about 6e-6. The bound is 1e-4 for the output.
void CheckFilteredDerivativeFollowsDouble() {
	DoubleFilteredDerivative reference64;
	IqFilteredDerivative reference24;

	double largest = 0.0;
	for (int step = 0; step < 400; ++step) {
		double reference = 0.3 * std::sin(0.02 * static_cast<double>(step));
		reference64.SetReference(reference).SetFeedback(0.0).Resolve();
		reference24.SetReference(iq24::FromFloat(static_cast<float>(reference))).SetFeedback(iq24::FromFloat(0.0f)).Resolve();

		double difference = std::fabs(reference64.Get() - static_cast<double>(reference24.Get().ToFloat()));
		if (difference > largest) {
			largest = difference;
		}
	}

	VHAL_CHECK(largest <= 1e-4);
}


using DoubleStepDerivative = PID::Controller<+[] {
	return PID::Builder<double>().Derivative(0.5).DerivativeFilter(50.0f).FixedRate(1000);
}>;

using IqStepDerivative = PID::Controller<+[] {
	return PID::Builder<iq24>().Derivative(0.5f).DerivativeFilter(50.0f).FixedRate(1000);
}>;


// The case whose rate of change overflowed iq24 before the stored gain: Kd 0.5 and a step of 0.256 at 1 kHz, held for 50 steps, then back.
// The stored gain Kd N / (1 + N Ts) is 23.8, so the term is 23.8 * 0.256 = 6.095 at the step (the double value). Bound from the analysis:
// the inputs round by 3e-8 each, the change by 6e-8, so one step's term is off by 23.8 * 6e-8 = 1.4e-6; the output recursion carries
// the error with the feedback 1 / 1.05, whose sum is at most 21 times a step, so 3e-5, and the rounding of the feedback adds about 1e-5.
// The bound is 1e-4.
void CheckFilteredStepBeyondRateRange() {
	DoubleStepDerivative reference64;
	IqStepDerivative reference24;

	double largest = 0.0;
	for (int step = 0; step < 200; ++step) {
		double reference = (step / 50) % 2 == 0 ? 0.0 : 0.256;
		reference64.SetReference(reference).SetFeedback(0.0).Resolve();
		reference24.SetReference(iq24::FromFloat(static_cast<float>(reference))).SetFeedback(iq24::FromFloat(0.0f)).Resolve();

		if (step == 50) {
			VHAL_CHECK_NEAR(reference64.Get(), 0.5 * 50.0 / 1.05 * 0.256, 1e-3);
		}
		double difference = std::fabs(reference64.Get() - static_cast<double>(reference24.Get().ToFloat()));
		if (difference > largest) {
			largest = difference;
		}
	}

	VHAL_CHECK(largest <= 1e-4);
}


// The integral coefficient Ki Ts is formed from the gain as given. With Ki = 2.9e-6 and a rate of 2 Hz (Ts = 0.5 s), Ki Ts is 24.33 LSB of
// iq24. The gain rounded to iq24 first is 49 LSB (0.34 LSB too large), and 0.5 times it is 24.5 LSB, which rounds to 25: the error of the
// old coefficient is 0.67 LSB. Formed from the float gain, the coefficient is 24.33 LSB and rounds to 24, an error of 0.33 LSB. The bound,
// derived before the run, is half an LSB (the one rounding of the coefficient). The builder and SetIntegral both form it from the float.
void CheckIntegralFormedFromGivenGain() {
	const float ki = 2.9e-6f;
	const double exact = static_cast<double>(ki) * 0.5 * 16777216.0;

	PID::Controller<+[] {
		return PID::Builder<iq24>().Proportional(1.0f).Integral(2.9e-6f).FixedRate(2);
	}> built;
	VHAL_CHECK(built.SetProportional(iq24::FromFloat(0.0f)) == ResultStatus::ok);
	built.SetReference(iq24::FromFloat(1.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	const int64_t builtRaw = static_cast<int64_t>(built.Get().raw);

	PID::Controller<+[] {
		return PID::Builder<iq24>().Proportional(1.0f).Integral(1.0f).FixedRate(2);
	}> set;
	VHAL_CHECK(set.SetProportional(iq24::FromFloat(0.0f)) == ResultStatus::ok);
	VHAL_CHECK(set.SetIntegral(ki) == ResultStatus::ok);
	set.SetReference(iq24::FromFloat(1.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	const int64_t setRaw = static_cast<int64_t>(set.Get().raw);

	const int64_t quantizedGain = static_cast<int64_t>(std::llround(static_cast<double>(ki) * 16777216.0));
	const int64_t before = static_cast<int64_t>(std::llround(static_cast<double>(quantizedGain) * 0.5));
	std::printf("integral coefficient: exact %.4f LSB, before (gain rounded first) %lld LSB, builder %lld, SetIntegral %lld LSB\n",
		exact, static_cast<long long>(before), static_cast<long long>(builtRaw), static_cast<long long>(setRaw));
	VHAL_CHECK(std::fabs(static_cast<double>(builtRaw) - exact) <= 0.5);
	VHAL_CHECK(builtRaw == setRaw);
}


// A scheduled derivative at 1 to 20 LSB of period, against double. The rows hold Kd = 5e-6 (its iq24 value is 84 LSB, and the reference uses
// that stored value), so the row's coefficient Kd / Ts is 5e-6 * rate, at most 84 in range. A change of 1 gives D = Kd_stored * rate. Bound,
// derived before the run: the row's coefficient is formed in float (two roundings, 2^-24 each) and rounded to the type (half an LSB), and
// the product with the change adds half an LSB; so the derivative is within |D| 2^-23 + 2^-23 of the exact value.
void CheckScheduledDerivativeAtFewLsb() {
	using PidController = PID::Controller<+[] {
		return PID::Builder<iq24>()
			.GainSchedule(PID::Table<float, 2>{{
				{0.0f, 0.0f, 0.0f, 5e-6f},
				{1.0f, 0.0f, 0.0f, 5e-6f}
			}})
			.VariableRate();
	}>;
	const double stored = static_cast<double>(iq24::FromFloat(5e-6f).raw) / 16777216.0;
	double largest = 0.0;
	double worstBound = 0.0;
	for (int lsbs = 1; lsbs <= 20; ++lsbs) {
		const uint32_t rate = static_cast<uint32_t>(std::round(16777216.0 / static_cast<double>(lsbs)));
		PidController controller;
		VHAL_CHECK(controller.SetSamplingFrequency(rate) == ResultStatus::ok);
		controller.SetReference(iq24::FromFloat(0.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
		controller.SetReference(iq24::FromFloat(0.0f)).SetFeedback(iq24::FromFloat(-1.0f)).Resolve();

		const double reference = stored * static_cast<double>(rate);
		const double value = static_cast<double>(controller.Get().raw) / 16777216.0;
		const double bound = std::fabs(reference) * 1.2e-7 + 1.2e-7;
		largest = std::max(largest, std::fabs(value - reference));
		worstBound = std::max(worstBound, bound);
	}
	std::printf("scheduled derivative at 1-20 LSB: largest difference %.9f (bound %.9f)\n", largest, worstBound);
	VHAL_CHECK(largest <= worstBound);
}


// A schedule row whose Kd / Ts is beyond the range refuses the rate: a row Kd of 0.2 at 1000 Hz is 200, beyond 128, so SetSamplingFrequency
// is outOfRange and the rate stays (the controller has no rate, and a rate of 100 Hz gives 20, which is accepted).
void CheckScheduleRateRefused() {
	PID::Controller<+[] {
		return PID::Builder<iq24>()
			.GainSchedule(PID::Table<float, 1>{{
				{0.0f, 0.0f, 0.0f, 0.2f}
			}})
			.VariableRate();
	}> controller;
	VHAL_CHECK(controller.SetSamplingFrequency(1000) == ResultStatus::outOfRange);
	VHAL_CHECK(controller.SetSamplingFrequency(100) == ResultStatus::ok);
}


// Anti-windup in iq24 against float (the review probe): a P of 1000 (Kp 10 at an error of 100) saturates the output at 4 for three steps,
// the back-calculation (Kb 100 1/s, Kb Ts = 0.005) moves the integrator by Kb Ts times the excess (about -996), then the error is released.
// Bound, derived before the run: each product of the IQ path rounds its coefficient by at most half an LSB (2^-25): Kb Ts times an excess
// of at most 1000 gives 1000 * 2^-25 = 3e-5 per step, and Ki Ts times an error of 100 gives 100 * 2^-25 = 3e-6. Over the three saturated
// steps and the release, the integrator differs by at most 4 * 3.3e-5 = 1.3e-4. The float path rounds its products by 2^-24 relative
// (values up to 1000, so 6e-5 per operation), which is of the same order. The bound on the output is 5e-4.
void CheckBackCalculationMatchesFloat() {
	using FloatPi = PID::Controller<+[] {
		return PID::Builder<float>().Proportional(10.0f).Integral(1.0f).BackCalculation(100.0f).OutputLimits(-4.0f, 4.0f).FixedRate(20000);
	}>;
	using IqPi = PID::Controller<+[] {
		return PID::Builder<iq24>().Proportional(10.0f).Integral(1.0f).BackCalculation(100.0f).OutputLimits(-4.0f, 4.0f).FixedRate(20000);
	}>;
	FloatPi floatPi;
	IqPi iqPi;
	const double bound = 5e-4;
	double largest = 0.0;
	for (int step = 0; step < 6; ++step) {
		const float reference = step < 3 ? 100.0f : 0.0f;
		floatPi.SetReference(reference).SetFeedback(0.0f).Resolve();
		iqPi.SetReference(iq24::FromFloat(reference)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
		const double difference = std::fabs(static_cast<double>(floatPi.Get()) - static_cast<double>(iqPi.Get().ToFloat()));
		largest = std::max(largest, difference);
		std::printf("anti-windup step %d: float %.6f, iq24 %.6f\n", step, static_cast<double>(floatPi.Get()),
			static_cast<double>(iqPi.Get().ToFloat()));
	}
	std::printf("anti-windup: largest difference %.6f (bound %.6f)\n", largest, bound);
	VHAL_CHECK(largest <= bound);
}


// The largest error and gain that fit the wide terms: Kp 127 at an error of 127 gives 16129, inside the bound of a term (2^(62 - 24) raw,
// which is 16384 in iq24 units), so the output is the output limit, 100, and the opposite sign gives -100. Derived before the run: no
// term reaches the bound, so nothing is clamped, and the limit is the only change.
void CheckLargestTermsFit() {
	PID::Controller<+[] {
		return PID::Builder<iq24>().Proportional(127.0f).Integral(127.0f).OutputLimits(-100.0f, 100.0f).FixedRate(20000);
	}> controller;

	controller.SetReference(iq24::FromFloat(127.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	VHAL_CHECK_EQ(controller.Get().raw, 100 * 16777216);

	controller.SetReference(iq24::FromFloat(-127.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	VHAL_CHECK_EQ(controller.Get().raw, -100 * 16777216);
}


// The derivative at the smallest period of the type: a rate of 2^24 Hz, a period of one LSB (2^-24). The step coefficient Kd / Ts is
// then Kd * 2^24, which fits the type for Kd = 5e-6 (83.9). A change of 0.5 gives 41.9 and a change of -1 gives -83.9, and both are
// inside the output limits of +-100. The bound, derived before the run: the coefficient is formed in float (two roundings, 2^-24 each,
// relative) and rounded to the type (half an LSB), and the product with the change is rounded (half an LSB), so the output is within
// |D| 2^-23 + 2^-23 of the exact value, where the change is exact.
void CheckDerivativeAtSmallestPeriod() {
	const float kd = 5e-6f;
	PID::Controller<+[] {
		return PID::Builder<iq24>().Proportional(0.0f).Derivative(5e-6f).OutputLimits(-100.0f, 100.0f).VariableRate();
	}> controller;
	VHAL_CHECK(controller.SetSamplingFrequency(16777216) == ResultStatus::ok);

	controller.SetReference(iq24::FromFloat(0.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	controller.SetReference(iq24::FromFloat(0.0f)).SetFeedback(iq24::FromFloat(-0.5f)).Resolve();
	const double first = static_cast<double>(kd) * 16777216.0 * 0.5;
	const double firstValue = static_cast<double>(controller.Get().raw) / 16777216.0;
	std::printf("smallest period: derivative %.9f (exact %.9f)\n", firstValue, first);
	VHAL_CHECK(std::fabs(firstValue - first) <= first * 1.2e-7 + 1e-7);

	controller.SetReference(iq24::FromFloat(0.0f)).SetFeedback(iq24::FromFloat(0.5f)).Resolve();
	const double second = -static_cast<double>(kd) * 16777216.0;
	const double secondValue = static_cast<double>(controller.Get().raw) / 16777216.0;
	VHAL_CHECK(std::fabs(secondValue - second) <= std::fabs(second) * 1.2e-7 + 1e-7);
}


// The derivative at 1 to 20 LSB of period, against double. The rate is round(2^24 / n), so the period is about n LSB. Kd is chosen so that
// its coefficient Kd / Ts is 50 (in range), and a change of 1 gives a derivative of 50. The reference is Kd_float * rate, with the float Kd
// the controller stores. Bound, derived before the run: the coefficient is within |50| 2^-23 + 2^-24 of Kd_float * rate (the float period and
// the float division, then the rounding to the type), and the product with the change of 1 adds half an LSB. So the bound is
// 50 * 2^-23 + 2^-23 = 6.0e-6.
void CheckDerivativeAtFewLsbAgainstDouble() {
	const double bound = 50.0 * 1.1920929e-7 + 1.2e-7;
	double largest = 0.0;
	for (int lsbs = 1; lsbs <= 20; ++lsbs) {
		const uint32_t rate = static_cast<uint32_t>(std::round(16777216.0 / static_cast<double>(lsbs)));
		const float kd = static_cast<float>(50.0 / static_cast<double>(rate));
		PID::Controller<+[] {
			return PID::Builder<iq24>().Proportional(0.0f).Derivative(1.0f).VariableRate();
		}> controller;
		controller.SetDerivative(kd);
		VHAL_CHECK(controller.SetSamplingFrequency(rate) == ResultStatus::ok);

		controller.SetReference(iq24::FromFloat(0.0f)).SetFeedback(iq24::FromFloat(-1.0f)).Resolve();
		const double reference = static_cast<double>(kd) * static_cast<double>(rate);
		const double difference = std::fabs(static_cast<double>(controller.Get().raw) / 16777216.0 - reference);
		largest = std::max(largest, difference);
	}
	std::printf("derivative at 1-20 LSB: largest difference %.9f (bound %.9f)\n", largest, bound);
	VHAL_CHECK(largest <= bound);
}


// A rate whose period rounds to zero in iq24 (10^8 Hz, period 10^-8 s, which is 0.17 LSB) is outOfRange, and a rate of zero is
// invalidParameter. Both are refused and the rate stays, so the next call steps at the old rate.
void CheckZeroPeriodKeepsState() {
	PID::Controller<+[] {
		return PID::Builder<iq24>().Proportional(1.0f).Integral(1.0f).OutputLimits(-100.0f, 100.0f).VariableRate();
	}> controller;
	VHAL_CHECK(controller.SetSamplingFrequency(20000) == ResultStatus::ok);
	controller.SetReference(iq24::FromFloat(1.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	const int32_t before = controller.Get().raw;
	VHAL_CHECK(before > 16777216);

	// A period of 0.17 LSB is refused (outOfRange), and the rate stays at 20 kHz: the next call steps.
	VHAL_CHECK(controller.SetSamplingFrequency(100000000) == ResultStatus::outOfRange);
	VHAL_CHECK(controller.SetSamplingFrequency(0) == ResultStatus::invalidParameter);
	controller.SetReference(iq24::FromFloat(50.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	VHAL_CHECK(controller.Get().raw != before);
}


// The sum of a saturating proportional term and an integrator of the opposite sign: Kp 1.44 and an error of 100 give a proportional term of
// 144, beyond the range of iq24 (128), and the integrator holds -100 (set by Tracking). The output is 144 - 100 = 44. The saturating sum would
// give 128 - 100 = 28. The bound is (|e| + 1) LSB, derived before the run: Kp is rounded to half an LSB, and the product with e adds at
// most half an LSB per unit of e, and the sum adds no rounding because it is formed wide.
void CheckWideSumOfSaturatingTerms() {
	const double lsb = 1.0 / 16777216.0;
	const double error = 100.0;

	PID::Controller<+[] {
		return PID::Builder<iq24>().Proportional(1.0f).Integral(1.0f).Tracking().FixedRate(20000);
	}> controller;
	VHAL_CHECK(controller.SetProportional(iq24::FromFloat(1.44f)) == ResultStatus::ok);
	VHAL_CHECK(controller.SetIntegral(iq24::FromFloat(0.0f)) == ResultStatus::ok);
	controller.SetTracking(true, iq24::FromFloat(-100.0f));
	controller.SetReference(iq24::FromFloat(0.0f)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();
	controller.SetTracking(false, iq24::FromFloat(0.0f));

	const iq24 kp = iq24::FromFloat(1.44f);
	controller.SetReference(iq24::FromFloat(static_cast<float>(error))).SetFeedback(iq24::FromFloat(0.0f)).Resolve();

	// The product is exact in raw units (the error is 100 times 2^24), so the output is Kp_raw * 100 - 100 exactly. Compared as raw values:
	// ToFloat would round to a float ulp of 4e-6 at 44.
	const int64_t expectedRaw = static_cast<int64_t>(kp.raw) * 100 - 100 * 16777216;
	const int64_t outputRaw = static_cast<int64_t>(controller.Get().raw);
	VHAL_CHECK_EQ(outputRaw, expectedRaw);

	// Against 44, the only error is the representation of Kp: 100 times |Kp_raw / 2^24 - 1.44|.
	const double representedKp = static_cast<double>(kp.raw) / 16777216.0;
	const double output = static_cast<double>(outputRaw) / 16777216.0;
	const double bound = 100.0 * std::fabs(representedKp - 1.44) + lsb;
	std::printf("wide sum: output %.9f, expected 44, bound %.9f\n", output, bound);
	VHAL_CHECK(std::fabs(output - 44.0) <= bound);
}


// The integral step with an error whose product Ki e is beyond iq24 (Ki = 29.32972, so Ki e is 1173 at e = 40, against the range
// of 128). The step is Ki Ts e with Ts = 1 / 20000, so it is 0.058659 at e = 40. The stored coefficient Ki Ts is rounded to iq24 by half
// an LSB (2^-24), and the product with e adds at most half an LSB per unit of e, and the output one more half LSB. The bound is therefore
// (|e| + 1) LSB, derived before the run: a step must not be cut at the range of the number type.
void CheckIntegralStepBeyondRange() {
	const double lsb = 1.0 / 16777216.0;
	const double gain = 29.32972;
	const double samplingTime = 1.0 / 20000.0;
	const float errors[] = { 0.5f, 2.0f, 4.0f, 40.0f };

	for (float errorValue : errors) {
		PID::Controller<+[] {
			return PID::Builder<iq24>().Proportional(1.0f).Integral(1.0f).FixedRate(20000);
		}> controller;
		VHAL_CHECK(controller.SetProportional(iq24::FromFloat(0.0f)) == ResultStatus::ok);
		VHAL_CHECK(controller.SetIntegral(iq24::FromFloat(static_cast<float>(gain))) == ResultStatus::ok);
		controller.SetReference(iq24::FromFloat(errorValue)).SetFeedback(iq24::FromFloat(0.0f)).Resolve();

		const double step = gain * samplingTime * static_cast<double>(errorValue);
		const double iqStep = static_cast<double>(controller.Get().ToFloat());
		const double bound = (std::fabs(static_cast<double>(errorValue)) + 1.0) * lsb;
		std::printf("integral step at error %.2f: double %.9f, iq24 %.9f, bound %.9f\n", static_cast<double>(errorValue), step, iqStep,
			bound);
		VHAL_CHECK(std::fabs(iqStep - step) <= bound);
	}
}


}


int main() {
	CheckIqFollowsFloat();
	CheckFilteredDerivativeFollowsDouble();
	CheckFilteredStepBeyondRateRange();
	CheckIntegralStepBeyondRange();
	CheckWideSumOfSaturatingTerms();
	CheckIntegralFormedFromGivenGain();
	CheckScheduledDerivativeAtFewLsb();
	CheckScheduleRateRefused();
	CheckBackCalculationMatchesFloat();
	CheckLargestTermsFit();
	CheckDerivativeAtSmallestPeriod();
	CheckDerivativeAtFewLsbAgainstDouble();
	CheckZeroPeriodKeepsState();
	return VhalCheck::Finish("TestPidIq");
}
