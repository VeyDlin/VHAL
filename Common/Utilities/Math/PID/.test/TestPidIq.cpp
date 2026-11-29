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
	controller.SetProportional(iq24::FromFloat(1.44f)).SetIntegral(iq24::FromFloat(0.0f));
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
		controller.SetProportional(iq24::FromFloat(0.0f)).SetIntegral(iq24::FromFloat(static_cast<float>(gain)));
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
	return VhalCheck::Finish("TestPidIq");
}
