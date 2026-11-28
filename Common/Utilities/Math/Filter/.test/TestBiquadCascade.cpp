#include <VHAL.h>
#include <Utilities/Math/Filter/BiquadCascade.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>


// Host tests of the cascade: a Butterworth of order four against its closed form (the pre-warped response is exact at the design's
// bilinear map), the run-time cascade against the constant one, and the IQ cascade against the double cascade of the same design.


namespace {


using Complex = std::complex<double>;


// The Butterworth Q values of order four: 1 / (2 cos(k pi / 8)) for k = 1 and 3.
constexpr double butterworthQ1 = 0.5411961;
constexpr double butterworthQ2 = 1.3065630;


using ButterworthFixed = FixedBiquadCascade<+[] {
	return CascadeDesign<float>()
		.Add(BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ1))
		.Add(BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ2));
}>;


using ButterworthDouble = FixedBiquadCascade<+[] {
	return CascadeDesign<double>()
		.Add(BiquadDesign<double>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ1))
		.Add(BiquadDesign<double>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ2));
}>;


using ButterworthIq = FixedBiquadCascade<+[] {
	return CascadeDesign<IQ<24>>()
		.Add(BiquadDesign<IQ<24>>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ1))
		.Add(BiquadDesign<IQ<24>>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ2));
}>;


// The steady response of a filter at an integer frequency: a cosine of amplitude 1 after 2000 warm-up samples, correlated over 1000 samples
// (a whole number of cycles in the window keeps the correlation exact).
template<typename Filter>
Complex MeasureResponse(Filter& filter, double frequency) {
	const int warmUp = 2000;
	const int window = 1000;
	double cosSum = 0.0;
	double sinSum = 0.0;
	for (int step = 0; step < warmUp + window; ++step) {
		double phase = 2.0 * std::numbers::pi * frequency * step / 1000.0;
		double output = static_cast<double>(filter.Process(static_cast<float>(std::cos(phase))));
		if (step >= warmUp) {
			cosSum += output * std::cos(phase);
			sinSum += output * std::sin(phase);
		}
	}
	return Complex(2.0 * cosSum / window, -2.0 * sinSum / window);
}


// The magnitude of the Butterworth of order four at f: 1 / sqrt(1 + (tan(pi f / fs) / tan(pi f0 / fs))^8).
double ButterworthMagnitude(double frequency) {
	double ratio = std::tan(std::numbers::pi * frequency / 1000.0) / std::tan(std::numbers::pi * 10.0 / 1000.0);
	return 1.0 / std::sqrt(1.0 + std::pow(ratio, 8.0));
}


void CheckButterworthAtCutoff() {
	// |H(f0)| = 1 / sqrt(2), within 1e-5 for float.
	ButterworthFixed filter;
	Complex response = MeasureResponse(filter, 10.0);
	VHAL_CHECK(std::fabs(std::abs(response) - 1.0 / std::sqrt(2.0)) <= 1e-5);
}


void CheckButterworthMagnitude() {
	// Against the closed form at 5, 10, 20, 50 and 100 Hz, within 0.01 dB (a relative 1.15e-3 in magnitude; the float error is about 1e-6).
	for (double frequency : {5.0, 10.0, 20.0, 50.0, 100.0}) {
		ButterworthFixed filter;
		double magnitude = std::abs(MeasureResponse(filter, frequency));
		double decibels = 20.0 * std::log10(magnitude / ButterworthMagnitude(frequency));
		VHAL_CHECK(std::fabs(decibels) <= 0.01);
	}
}


void CheckRunTimeMatchesConstant() {
	// The run-time cascade (float setup) against the constant cascade (double): the coefficients differ by float rounding. Bound 1e-5
	// on the response at the design frequencies, which the Butterworth poles (radius 0.94) do not amplify much.
	BiquadCascade<float, 2> runTime;
	VHAL_CHECK(runTime.Set(0, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ1)) == SectionStatus::Applied);
	VHAL_CHECK(runTime.Set(1, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ2)) == SectionStatus::Applied);
	ButterworthDouble constant;
	double worst = 0.0;
	for (int step = 0; step < 1000; ++step) {
		float input = static_cast<float>(std::sin(2.0 * std::numbers::pi * 10.0 * step / 1000.0) + 0.5 * std::sin(2.0 * std::numbers::pi * 30.0 * step / 1000.0));
		double expected = constant.Process(static_cast<double>(input));
		double actual = static_cast<double>(runTime.Process(input));
		worst = std::max(worst, std::fabs(actual - expected));
	}
	VHAL_CHECK(worst <= 1e-5);
}


void CheckIqCascadeAgainstDouble() {
	// IQ<24> sections against the double cascade, on a multitone of amplitude 0.75 over 2000 samples. The IQ input is the quantized value,
	// the same for both. Bound 1e-4: two sections each add the one-step error of the single section (8e-6 measured on one section).
	ButterworthIq fixedPoint;
	ButterworthDouble reference;
	double worst = 0.0;
	for (int step = 0; step < 2000; ++step) {
		double t = static_cast<double>(step) / 1000.0;
		IQ<24> input = IQ<24>::FromFloat(static_cast<float>(
			0.25 * std::sin(2.0 * std::numbers::pi * 2.0 * t)
			+ 0.25 * std::sin(2.0 * std::numbers::pi * 5.0 * t)
			+ 0.25 * std::sin(2.0 * std::numbers::pi * 30.0 * t)));
		double expected = reference.Process(static_cast<double>(input.ToFloat()));
		double actual = static_cast<double>(fixedPoint.Process(input).ToFloat());
		worst = std::max(worst, std::fabs(actual - expected));
	}
	VHAL_CHECK(worst <= 1e-4);
}


}


void CheckRunTimeRefusalAndReset() {
	// A section design that does not fit (a 20 dB peak at 200 Hz with Q = 0.25 in IQ<24>, numerator term 7.51, see TestBiquad) is refused and
	// keeps the section it had. A NaN in the float cascade stays in its states until Reset clears them.
	BiquadCascade<IQ<24>, 2, IQ<27>> cascade;
	VHAL_CHECK(cascade.Set(0, BiquadDesign<IQ<24>, IQ<27>>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ1)) == SectionStatus::Applied);
	VHAL_CHECK(cascade.Set(1, BiquadDesign<IQ<24>, IQ<27>>().Peaking().CutoffHz(200.0).SampleHz(1000.0).Quality(0.25).GainDb(20.0))
		== SectionStatus::CoefficientOutOfRange);

	BiquadCascade<float, 2> floatCascade;
	VHAL_CHECK(floatCascade.Set(0, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ1)) == SectionStatus::Applied);
	VHAL_CHECK(floatCascade.Set(1, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ2)) == SectionStatus::Applied);
	floatCascade.Process(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(std::isnan(floatCascade.Process(0.0f)));
	floatCascade.Reset();
	BiquadCascade<float, 2> fresh;
	VHAL_CHECK(fresh.Set(0, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ1)) == SectionStatus::Applied);
	VHAL_CHECK(fresh.Set(1, BiquadDesign<float>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(butterworthQ2)) == SectionStatus::Applied);
	VHAL_CHECK(floatCascade.Process(1.0f) == fresh.Process(1.0f));
}


int main() {
	CheckButterworthAtCutoff();
	CheckButterworthMagnitude();
	CheckRunTimeMatchesConstant();
	CheckIqCascadeAgainstDouble();
	CheckRunTimeRefusalAndReset();
	return VhalCheck::Finish("TestBiquadCascade");
}
