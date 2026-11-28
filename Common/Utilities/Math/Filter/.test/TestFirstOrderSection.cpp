#include <VHAL.h>
#include <Utilities/Math/Filter/FirstOrderSection.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the first-order Tustin section: the step response of a low-pass against its closed form, and the IQ form against the
// float form with the same coefficients.


namespace {


// The step response of the bilinear low-pass H(s) = 1 / (1 + s), pre-warped at the cut-off, is 1 - e^{-t} at the analogue time t, so
// the samples hold (1 - exp(-t_n)) only approximately; the check is the final value and the DC gain.
void CheckStepSettlesToOne() {
	FirstOrderSection<float> section;
	section.Set(Discretize::TustinFirstOrder<float>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));
	float output = 0.0f;
	for (int step = 0; step < 2000; ++step) {
		output = section.Process(1.0f);
	}
	VHAL_CHECK(std::fabs(output - 1.0f) <= 1e-5f);
}


void CheckCutoffGainIsOneOverRootTwo() {
	// The steady-state amplitude of a sine at the cut-off: the response is 1 / sqrt(2) by the prototype, bound 1e-4 for float.
	const double cutoff = 10.0;
	const double rate = 1000.0;
	FirstOrderSection<float> section;
	section.Set(Discretize::TustinFirstOrder<float>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));
	const int samples = 4000;
	const int windowStart = 2000;
	double cosSum = 0.0;
	double sinSum = 0.0;
	for (int step = 0; step < samples; ++step) {
		double t = static_cast<double>(step) / rate;
		double phase = 2.0 * 3.14159265358979323846 * cutoff * t;
		float output = section.Process(static_cast<float>(std::sin(phase)));
		if (step >= windowStart) {
			cosSum += static_cast<double>(output) * std::cos(phase);
			sinSum += static_cast<double>(output) * std::sin(phase);
		}
	}
	// Twenty whole cycles are in the 2000-sample window, so the correlation separates the tone.
	double amplitude = 2.0 * std::sqrt(cosSum * cosSum + sinSum * sinSum) / (samples - windowStart);
	VHAL_CHECK(std::fabs(amplitude - 1.0 / std::sqrt(2.0)) <= 1e-4);
}


void CheckIqAgainstFloat() {
	// The IQ<24> section with the same design, on a multitone of amplitude 0.75: the coefficient rounding is 2^-24 relative, and the
	// bound is 1e-5 (the state rounding adds a few 2^-24 per step).
	FirstOrderSection<float> reference;
	reference.Set(Discretize::TustinFirstOrder<float>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));

	FirstOrderSection<IQ<24>> fixedPoint;
	fixedPoint.Set(Discretize::TustinFirstOrder<IQ<24>>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f)));

	double worst = 0.0;
	for (int step = 0; step < 2000; ++step) {
		double t = static_cast<double>(step) / 1000.0;
		float input = static_cast<float>(
			0.25 * std::sin(2.0 * 3.14159265358979323846 * 2.0 * t)
			+ 0.25 * std::sin(2.0 * 3.14159265358979323846 * 5.0 * t)
			+ 0.25 * std::sin(2.0 * 3.14159265358979323846 * 30.0 * t));
		float expected = reference.Process(input);
		float actual = fixedPoint.Process(IQ<24>::FromFloat(input)).ToFloat();
		double difference = std::fabs(static_cast<double>(actual) - static_cast<double>(expected));
		if (difference > worst) {
			worst = difference;
		}
	}
	VHAL_CHECK(worst <= 1e-5);
}


}


int main() {
	CheckStepSettlesToOne();
	CheckCutoffGainIsOneOverRootTwo();
	CheckIqAgainstFloat();
	return VhalCheck::Finish("TestFirstOrderSection");
}
