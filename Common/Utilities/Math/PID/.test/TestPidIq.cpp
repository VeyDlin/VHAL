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


}


int main() {
	CheckIqFollowsFloat();
	CheckFilteredDerivativeFollowsDouble();
	return VhalCheck::Finish("TestPidIq");
}
