#include <VHAL.h>
#include <Utilities/Math/Filter/FirstOrderSection.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>


// Host tests of the first-order Tustin section: the step response of a low-pass against its closed form, and the IQ form against the
// double form of the same design.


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


void CheckIqAgainstDouble() {
	// The IQ<24> section with the Tustin design of a 10 Hz low-pass at 1000 Hz, against the double section of the same design, on a
	// multitone of amplitude 0.75 over 2000 samples. The input is the IQ-quantized value, so both sections see the same samples.
	// Analysis of the bound: the coefficients are rounded to IQ<24>, by at most 2^-25 = 3.0e-8 each. The DC gain of the section is 1 and
	// its sensitivity to each coefficient is 1 / (1 + A1), about 16 here (A1 = -0.94), so the three coefficient roundings move the steady
	// output by at most 3 * 16 * 3.0e-8 = 1.5e-6 per unit of input, and by 1.1e-6 for amplitude 0.75. The carried remainder keeps the
	// output rounding to one unit (6.0e-8). Bound 2e-6.
	FirstOrderSection<double> reference;
	reference.Set(Discretize::TustinFirstOrder<double>(1.0, 0.0, 1.0, 1.0, Discretize::Prewarp(10.0, 1000.0)));

	FirstOrderSection<IQ<24>> fixedPoint;
	fixedPoint.Set(Discretize::TustinFirstOrder<IQ<24>>(1.0, 0.0, 1.0, 1.0, Discretize::Prewarp(10.0, 1000.0)));

	double worst = 0.0;
	for (int step = 0; step < 2000; ++step) {
		double t = static_cast<double>(step) / 1000.0;
		IQ<24> input = IQ<24>::FromFloat(static_cast<float>(
			0.25 * std::sin(2.0 * 3.14159265358979323846 * 2.0 * t)
			+ 0.25 * std::sin(2.0 * 3.14159265358979323846 * 5.0 * t)
			+ 0.25 * std::sin(2.0 * 3.14159265358979323846 * 30.0 * t)));
		double expected = reference.Process(static_cast<double>(input.ToFloat()));
		double actual = static_cast<double>(fixedPoint.Process(input).ToFloat());
		double difference = std::fabs(actual - expected);
		if (difference > worst) {
			worst = difference;
		}
	}
	VHAL_CHECK(worst <= 2e-6);
}


void CheckRefusalKeepsCoefficients() {
	// A coefficient of magnitude 5 does not fit IQ<24> (the range is 4), so the set is refused and the section keeps the earlier coefficients.
	// The output of the refused section is then that of the section that never saw the refused set, bit for bit. An infinite float
	// coefficient is refused the same way.
	const Discretize::FirstOrderCoefficients<IQ<24>> good = Discretize::TustinFirstOrder<IQ<24>>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f));
	Discretize::FirstOrderCoefficients<IQ<24>> bad = good;
	bad.b0 = IQ<24>::FromFloat(5.0f);

	FirstOrderSection<IQ<24>> kept;
	VHAL_CHECK(kept.Set(good) == SectionStatus::Applied);
	FirstOrderSection<IQ<24>> refused;
	VHAL_CHECK(refused.Set(good) == SectionStatus::Applied);
	VHAL_CHECK(refused.Set(bad) == SectionStatus::CoefficientOutOfRange);

	bool same = true;
	for (int step = 0; step < 200; ++step) {
		IQ<24> input = IQ<24>::FromFloat(static_cast<float>(0.5 * std::sin(0.05 * step)));
		if (kept.Process(input).raw != refused.Process(input).raw) {
			same = false;
		}
	}
	VHAL_CHECK(same);

	FirstOrderSection<float> floatSection;
	Discretize::FirstOrderCoefficients<float> infinite;
	infinite.a1 = std::numeric_limits<float>::infinity();
	VHAL_CHECK(floatSection.Set(infinite) == SectionStatus::CoefficientOutOfRange);
}


void CheckResetClearsNan() {
	// A NaN input makes the state NaN for every later output; Reset returns the section to the output of a new one.
	const Discretize::FirstOrderCoefficients<float> design = Discretize::TustinFirstOrder<float>(1.0f, 0.0f, 1.0f, 1.0f, Discretize::Prewarp(10.0f, 1000.0f));
	FirstOrderSection<float> section;
	section.Set(design);
	section.Process(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(std::isnan(section.Process(0.0f)));
	section.Reset();

	FirstOrderSection<float> fresh;
	fresh.Set(design);
	bool same = true;
	for (int step = 0; step < 100; ++step) {
		float input = static_cast<float>(std::sin(0.1 * step));
		if (section.Process(input) != fresh.Process(input)) {
			same = false;
		}
	}
	VHAL_CHECK(same);
}


}


int main() {
	CheckStepSettlesToOne();
	CheckCutoffGainIsOneOverRootTwo();
	CheckIqAgainstDouble();
	CheckRefusalKeepsCoefficients();
	CheckResetClearsNan();
	return VhalCheck::Finish("TestFirstOrderSection");
}
