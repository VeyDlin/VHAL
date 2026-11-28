#include <VHAL.h>
#include <Utilities/Math/Filter/Biquad.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>


// Host tests of the biquad. The reference of every response is the RBJ cookbook transfer function, written out here in double, so it
// does not depend on the library's coefficients. The responses of the filters are measured from their output (a steady sine over a
// whole number of cycles). The bounds are those stated in the comments, set from the analysis before the run. Every accuracy check of
// an IQ or float section compares with a double section of the same design.


namespace {


using Complex = std::complex<double>;


constexpr double sampleHz = 1000.0;
constexpr double cutoffHz = 100.0;
constexpr double lowQ = 0.70710678118654752440;
constexpr double peakDb = 6.0;


// The RBJ cookbook section, normalized to a0 = 1, as the double arrays b0 b1 b2 a1 a2.
struct Cookbook {
	double b0;
	double b1;
	double b2;
	double a1;
	double a2;
};


Cookbook CookbookSection(BiquadShape shape, double f0, double rate, double q, double dB) {
	double w0 = 2.0 * std::numbers::pi * f0 / rate;
	double cosW0 = std::cos(w0);
	double alpha = std::sin(w0) / (2.0 * q);
	double amplitude = std::pow(10.0, dB / 40.0);
	double a0 = 1.0 + alpha;
	Cookbook section{};
	switch (shape) {
		case BiquadShape::LowPass:
			section = {(1.0 - cosW0) / 2.0, 1.0 - cosW0, (1.0 - cosW0) / 2.0, -2.0 * cosW0, 1.0 - alpha};
			break;
		case BiquadShape::HighPass:
			section = {(1.0 + cosW0) / 2.0, -(1.0 + cosW0), (1.0 + cosW0) / 2.0, -2.0 * cosW0, 1.0 - alpha};
			break;
		case BiquadShape::BandPass:
			section = {alpha, 0.0, -alpha, -2.0 * cosW0, 1.0 - alpha};
			break;
		case BiquadShape::Notch:
			section = {1.0, -2.0 * cosW0, 1.0, -2.0 * cosW0, 1.0 - alpha};
			break;
		case BiquadShape::Peaking:
			a0 = 1.0 + alpha / amplitude;
			section = {1.0 + alpha * amplitude, -2.0 * cosW0, 1.0 - alpha * amplitude, -2.0 * cosW0, 1.0 - alpha / amplitude};
			break;
		default:
			section = {1.0, 0.0, 0.0, 0.0, 0.0};
			break;
	}
	section.b0 /= a0;
	section.b1 /= a0;
	section.b2 /= a0;
	section.a1 /= a0;
	section.a2 /= a0;
	return section;
}


// H(e^{j 2 pi f / fs}) of a cookbook section.
Complex CookbookResponse(const Cookbook& c, double frequency, double rate) {
	Complex z1 = std::polar(1.0, -2.0 * std::numbers::pi * frequency / rate);
	Complex z2 = z1 * z1;
	return (c.b0 + c.b1 * z1 + c.b2 * z2) / (1.0 + c.a1 * z1 + c.a2 * z2);
}


// Sets a filter to the design of a shape. The design is refused when a coefficient does not fit, so the status is checked.
template<RealType Signal, RealType Coefficient = Signal>
void SetShape(Biquad<Signal, Coefficient>& filter, BiquadShape shape, double cutoff, double rate, double quality, double dB) {
	BiquadDesign<Signal, Coefficient> design;
	switch (shape) {
		case BiquadShape::LowPass:
			VHAL_CHECK(filter.Set(design.LowPass().CutoffHz(cutoff).SampleHz(rate).Quality(quality)) == ResultStatus::ok);
			break;
		case BiquadShape::HighPass:
			VHAL_CHECK(filter.Set(design.HighPass().CutoffHz(cutoff).SampleHz(rate).Quality(quality)) == ResultStatus::ok);
			break;
		case BiquadShape::BandPass:
			VHAL_CHECK(filter.Set(design.BandPass().CutoffHz(cutoff).SampleHz(rate).Quality(quality)) == ResultStatus::ok);
			break;
		case BiquadShape::Notch:
			VHAL_CHECK(filter.Set(design.Notch().CutoffHz(cutoff).SampleHz(rate).Quality(quality)) == ResultStatus::ok);
			break;
		default:
			VHAL_CHECK(filter.Set(design.Peaking().CutoffHz(cutoff).SampleHz(rate).Quality(quality).GainDb(dB)) == ResultStatus::ok);
			break;
	}
}


// The steady response of a filter of a shape at frequency f: a cosine of amplitude 1 after 2000 warm-up samples, correlated over 1000
// samples. A whole number of cycles in the window keeps the correlation exact (f is an integer and the rate is 1000 Hz).
template<RealType T>
Complex MeasureResponse(BiquadShape shape, double cutoff, double quality, double dB, double frequency) {
	Biquad<T> filter;
	SetShape<T>(filter, shape, cutoff, sampleHz, quality, dB);
	const int warmUp = 2000;
	const int window = 1000;
	double cosSum = 0.0;
	double sinSum = 0.0;
	for (int step = 0; step < warmUp + window; ++step) {
		double phase = 2.0 * std::numbers::pi * frequency * step / sampleHz;
		double output = static_cast<double>(filter.Process(static_cast<T>(std::cos(phase))));
		if (step >= warmUp) {
			cosSum += output * std::cos(phase);
			sinSum += output * std::sin(phase);
		}
	}
	return Complex(2.0 * cosSum / window, -2.0 * sinSum / window);
}


// The largest difference between the measured response and the cookbook, over 10, 100 and 300 Hz, at the cut-off of 100 Hz.
template<RealType T>
double MaxResponseError(BiquadShape shape, double quality, double dB) {
	Cookbook reference = CookbookSection(shape, cutoffHz, sampleHz, quality, dB);
	double worst = 0.0;
	for (double frequency : {10.0, 100.0, 300.0}) {
		double error = std::abs(MeasureResponse<T>(shape, cutoffHz, quality, dB, frequency) - CookbookResponse(reference, frequency, sampleHz));
		worst = std::max(worst, error);
	}
	return worst;
}


// Bound 1e-5 for float: the rounding of the state-variable sums over 1000 samples is about 1e-7, and the worst of the five shapes measured 1.7e-7.
// Bound 1e-9 for double.
void CheckFloatAgainstCookbook() {
	VHAL_CHECK(MaxResponseError<float>(BiquadShape::LowPass, lowQ, 0.0) <= 1e-5);
	VHAL_CHECK(MaxResponseError<float>(BiquadShape::HighPass, lowQ, 0.0) <= 1e-5);
	VHAL_CHECK(MaxResponseError<float>(BiquadShape::BandPass, lowQ, 0.0) <= 1e-5);
	VHAL_CHECK(MaxResponseError<float>(BiquadShape::Notch, lowQ, 0.0) <= 1e-5);
	VHAL_CHECK(MaxResponseError<float>(BiquadShape::Peaking, 1.0, peakDb) <= 1e-5);
}


void CheckDoubleAgainstCookbook() {
	VHAL_CHECK(MaxResponseError<double>(BiquadShape::LowPass, lowQ, 0.0) <= 1e-9);
	VHAL_CHECK(MaxResponseError<double>(BiquadShape::HighPass, lowQ, 0.0) <= 1e-9);
	VHAL_CHECK(MaxResponseError<double>(BiquadShape::BandPass, lowQ, 0.0) <= 1e-9);
	VHAL_CHECK(MaxResponseError<double>(BiquadShape::Notch, lowQ, 0.0) <= 1e-9);
	VHAL_CHECK(MaxResponseError<double>(BiquadShape::Peaking, 1.0, peakDb) <= 1e-9);
}


void CheckGainsAtCutoff() {
	// Closed forms at f0: low-pass and high-pass |H| = Q, band-pass |H| = 1, notch |H| = 0, peaking |H| = 10^(dB/20). Bound 1e-5.
	const double quality = 2.0;
	Complex low = MeasureResponse<double>(BiquadShape::LowPass, cutoffHz, quality, 0.0, cutoffHz);
	Complex high = MeasureResponse<double>(BiquadShape::HighPass, cutoffHz, quality, 0.0, cutoffHz);
	Complex band = MeasureResponse<double>(BiquadShape::BandPass, cutoffHz, quality, 0.0, cutoffHz);
	Complex notch = MeasureResponse<double>(BiquadShape::Notch, cutoffHz, quality, 0.0, cutoffHz);
	Complex peak = MeasureResponse<double>(BiquadShape::Peaking, cutoffHz, quality, peakDb, cutoffHz);

	VHAL_CHECK(std::fabs(std::abs(low) - quality) <= 1e-5);
	VHAL_CHECK(std::fabs(std::abs(high) - quality) <= 1e-5);
	VHAL_CHECK(std::fabs(std::abs(band) - 1.0) <= 1e-5);
	VHAL_CHECK(std::abs(notch) <= 1e-5);
	VHAL_CHECK(std::fabs(std::abs(peak) - std::pow(10.0, peakDb / 20.0)) <= 1e-5);
}


// The final value of a unit step through a low-pass of Q = 1/sqrt(2), for one cut-off. Bound 1e-5.
float StepFinalError(double cutoff) {
	Biquad<float> filter;
	SetShape<float>(filter, BiquadShape::LowPass, cutoff, 1000.0, lowQ, 0.0);
	float output = 0.0f;
	for (int step = 0; step < 20000; ++step) {
		output = filter.Process(1.0f);
	}
	return std::fabs(output - 1.0f);
}


void CheckLowPassStepFinalValue() {
	VHAL_CHECK(StepFinalError(10.0) <= 1e-5f);
	VHAL_CHECK(StepFinalError(5.0) <= 1e-5f);
	VHAL_CHECK(StepFinalError(1.0) <= 1e-5f);
}


void CheckLowPassStepOvershoot() {
	// Q = 1 / sqrt(2) at fc / fs = 0.005: the continuous overshoot is exp(-pi) = 4.32 %. The bound is 0.003 (0.3 percentage points). The
	// measured difference from exp(-pi) is 1.5e-5.
	Biquad<float> filter;
	SetShape<float>(filter, BiquadShape::LowPass, 5.0, 1000.0, lowQ, 0.0);
	double peak = 0.0;
	for (int step = 0; step < 4000; ++step) {
		peak = std::max(peak, static_cast<double>(filter.Process(1.0f)));
	}
	VHAL_CHECK(std::fabs((peak - 1.0) - std::exp(-std::numbers::pi)) <= 0.003);
}


// The constant design, computed in double at compile time, and the run-time design in float, sample by sample.
using FixedNotch = FixedBiquad<+[] {
	return BiquadDesign<float>().Notch().CutoffHz(50.0).SampleHz(1000.0).Quality(30.0);
}>;


void CheckFixedAndRunTimeAgainstDouble() {
	// The constant notch (double design, float state) and the run-time notch (float design, float state) against the double design, on a
	// 50 Hz and a 200 Hz input of amplitude 1 over 500 samples. Analysis of the bound: the float rounding of each coefficient is about
	// 6e-8 absolute (the state-variable a1 is near 1). The poles have radius 0.995, so the output sensitivity to a coefficient is about
	// 1 / (1 - 0.995) = 200, and the two tones add up to an amplitude of 2. The sum of these terms is about 2.4e-5, and the bound is 1e-4.
	constexpr BiquadDetail::Section<float, float> constant = BiquadDesign<float>()
		.Notch()
		.CutoffHz(50.0)
		.SampleHz(1000.0)
		.Quality(30.0)
		.ExactCoefficients();
	static_assert(constant.m0 == 1.0f);

	FixedNotch fixed;
	Biquad<float> runTime;
	VHAL_CHECK(runTime.Set(BiquadDesign<float>().Notch().CutoffHz(50.0).SampleHz(1000.0).Quality(30.0)) == ResultStatus::ok);
	Biquad<double> reference;
	VHAL_CHECK(reference.Set(BiquadDesign<double>().Notch().CutoffHz(50.0).SampleHz(1000.0).Quality(30.0)) == ResultStatus::ok);
	double worstFixed = 0.0;
	double worstRunTime = 0.0;
	for (int step = 0; step < 500; ++step) {
		float input = static_cast<float>(std::sin(2.0 * std::numbers::pi * 50.0 * step / 1000.0) + std::sin(2.0 * std::numbers::pi * 200.0 * step / 1000.0));
		double expected = reference.Process(static_cast<double>(input));
		worstFixed = std::max(worstFixed, std::fabs(static_cast<double>(fixed.Process(input)) - expected));
		worstRunTime = std::max(worstRunTime, std::fabs(static_cast<double>(runTime.Process(input)) - expected));
	}
	VHAL_CHECK(worstFixed <= 1e-4);
	VHAL_CHECK(worstRunTime <= 1e-4);
}


void CheckNotchRemovesResonance() {
	// Input: 50 Hz and 120 Hz, amplitude 1 each. The 50 Hz output decays with the time constant Q / (pi f0) = 0.19 s, so the window is
	// taken from 2 s, where the residue is below 1e-4 of the input. Both tones are whole cycles in the 1 s window.
	// Bound: the 50 Hz amplitude at most 1e-3; the 120 Hz amplitude within 1e-3 of the cookbook gain.
	Biquad<float> filter;
	VHAL_CHECK(filter.Set(BiquadDesign<float>().Notch().CutoffHz(50.0).SampleHz(1000.0).Quality(30.0)) == ResultStatus::ok);

	const int windowStart = 2000;
	const int windowLength = 1000;
	double cos50 = 0.0;
	double sin50 = 0.0;
	double cos120 = 0.0;
	double sin120 = 0.0;
	for (int step = 0; step < windowStart + windowLength; ++step) {
		double t = static_cast<double>(step) / sampleHz;
		float input = static_cast<float>(std::sin(2.0 * std::numbers::pi * 50.0 * t) + std::sin(2.0 * std::numbers::pi * 120.0 * t));
		double output = static_cast<double>(filter.Process(input));
		if (step >= windowStart) {
			double phase50 = 2.0 * std::numbers::pi * 50.0 * t;
			double phase120 = 2.0 * std::numbers::pi * 120.0 * t;
			cos50 += output * std::cos(phase50);
			sin50 += output * std::sin(phase50);
			cos120 += output * std::cos(phase120);
			sin120 += output * std::sin(phase120);
		}
	}
	double amplitude50 = 2.0 * std::sqrt(cos50 * cos50 + sin50 * sin50) / windowLength;
	double amplitude120 = 2.0 * std::sqrt(cos120 * cos120 + sin120 * sin120) / windowLength;

	VHAL_CHECK(amplitude50 <= 1e-3);
	double expected120 = std::abs(CookbookResponse(CookbookSection(BiquadShape::Notch, 50.0, sampleHz, 30.0, 0.0), 120.0, sampleHz));
	VHAL_CHECK(std::fabs(amplitude120 - expected120) <= 1e-3);
}


// The largest output difference of an IQ section from the double section of the same shape, over a multitone. The input is the
// IQ-quantized value, so both sections see the same samples (an IQ value is exact in double).
template<RealType IqType, RealType Coefficient>
double MaxIqDifference(BiquadShape shape, double cutoff, double rate, int samples, double quality, double dB) {
	Biquad<double> reference;
	SetShape<double>(reference, shape, cutoff, rate, quality, dB);

	Biquad<IqType, Coefficient> fixedPoint;
	SetShape<IqType, Coefficient>(fixedPoint, shape, cutoff, rate, quality, dB);

	double worst = 0.0;
	for (int step = 0; step < samples; ++step) {
		double t = static_cast<double>(step) / rate;
		float input = static_cast<float>(
			0.25 * std::sin(2.0 * std::numbers::pi * 2.0 * t)
			+ 0.25 * std::sin(2.0 * std::numbers::pi * 5.0 * t)
			+ 0.25 * std::sin(2.0 * std::numbers::pi * 30.0 * t));
		IqType quantized = IqType::FromFloat(input);
		double expected = reference.Process(static_cast<double>(quantized.ToFloat()));
		double actual = static_cast<double>(fixedPoint.Process(quantized).ToFloat());
		worst = std::max(worst, std::fabs(actual - expected));
	}
	return worst;
}


void CheckIq24AgainstDouble() {
	// fc / fs = 0.01, IQ<24> signal and coefficients, multitone of amplitude 0.75 over 2000 samples. Analysis of the bound: each coefficient
	// is rounded to the grid of 2^-24 (an error of at most 2^-25). The DC gain of the low-pass is b0 * 4 / dc with b0 = K^2 n = 9.6e-4, and one unit of b0 is
	// 6.0e-8, so the rounding of b0 moves the gain by at most 0.5 * 6.0e-8 / 9.6e-4 = 3.1e-5, which is 2.3e-5 for the amplitude 0.75.
	// Bound 1e-4 covers that and the output rounding. Measured 8.5e-6.
	VHAL_CHECK((MaxIqDifference<IQ<24>, IQ<24>>(BiquadShape::LowPass, 10.0, 1000.0, 2000, lowQ, 0.0) <= 1e-4));
}


void CheckIq20Coefficients27AgainstDouble() {
	// fc / fs = 1e-3, IQ<20> signal and IQ<27> coefficients, multitone of amplitude 0.75 over 4000 samples. The run-time design forms
	// the denominator offsets directly, so its coefficients are those of the constant design, each rounded once to 2^-27. Analysis of
	// the bound: the gain of the low-pass at DC is 4 b0 / dc with b0 = K^2 n = 9.8e-6 and dc = 4 b0. One unit of b0 is 7.5e-9, so the
	// rounding of b0 changes that gain by at most 0.5 * 7.5e-9 / 9.8e-6 = 3.8e-4, which is 2.9e-4 at amplitude 0.75. The bound is 1e-3,
	// which covers that term with a margin for the tones away from DC. Measured 2.0e-5 for both the run-time and the constant design.
	VHAL_CHECK((MaxIqDifference<IQ<20>, IQ<27>>(BiquadShape::LowPass, 1.0, 1000.0, 4000, lowQ, 0.0) <= 1e-3));
}


void CheckIqShapesAgainstDouble() {
	// IQ<24> signal and IQ<27> coefficients, every shape at 10 Hz and 1000 Hz (Q = 1 / sqrt(2), and Q = 1 with 6 dB for the peak), multitone
	// of amplitude 0.75 over 2000 samples. Analysis of the bound: the rounding of the low-pass b0 = 9.6e-4 to 2^-27 costs at most 3.9e-6 in
	// gain, and the output rounding of IQ<24> is 6.0e-8 per sample. Bound 1e-5. Measured 1.2e-6 at the largest (low-pass and 6 dB peak).
	VHAL_CHECK((MaxIqDifference<IQ<24>, IQ<27>>(BiquadShape::LowPass, 10.0, 1000.0, 2000, lowQ, 0.0) <= 1e-5));
	VHAL_CHECK((MaxIqDifference<IQ<24>, IQ<27>>(BiquadShape::HighPass, 10.0, 1000.0, 2000, lowQ, 0.0) <= 1e-5));
	VHAL_CHECK((MaxIqDifference<IQ<24>, IQ<27>>(BiquadShape::BandPass, 10.0, 1000.0, 2000, lowQ, 0.0) <= 1e-5));
	VHAL_CHECK((MaxIqDifference<IQ<24>, IQ<27>>(BiquadShape::Notch, 10.0, 1000.0, 2000, lowQ, 0.0) <= 1e-5));
	VHAL_CHECK((MaxIqDifference<IQ<24>, IQ<27>>(BiquadShape::Peaking, 10.0, 1000.0, 2000, 1.0, 6.0) <= 1e-5));
}


void CheckRunTimeRefusalKeepsCoefficients() {
	// The derived limits: floor((2^63 - 1 - 2^(q-1)) / (5 * 2^31)) raw units, the same for every q up to 27 (858993459).
	static_assert(FilterArithmetic::CoefficientRawLimit<IQ<27>>() == 858993459);
	static_assert(FilterArithmetic::CoefficientRawLimit<IQ<24>>() == 858993459);
	static_assert(FilterArithmetic::CoefficientLimit<IQ<27>>() > 6.39 && FilterArithmetic::CoefficientLimit<IQ<27>>() < 6.41);
	// A peak of 20 dB at 200 Hz, fs = 1000 Hz and Q = 0.25: K = tan(pi 0.2) = 0.7265, A = 3.162, the damping K / Q = 2.906, and
	// n = 1 / (1 + K/(AQ) + K^2) = 0.4087. The numerator term 2 (K/Q) A n = 7.51. The raw limit of IQ<27> is 6.4 in value (858993459 raw
	// units, see FilterArithmetic::CoefficientRawLimit), so the design does not fit IQ<27> and is refused. The limit of IQ<24> is 51.2, so
	// the same design fits IQ<24>. The refused section keeps the coefficients of the earlier design, so the output is the same as a filter
	// that never saw the refused design. A float section takes the same design, since a float coefficient fits when finite.
	const int samples = 500;
	Biquad<IQ<24>, IQ<27>> kept;
	VHAL_CHECK(kept.Set(BiquadDesign<IQ<24>, IQ<27>>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(lowQ)) == ResultStatus::ok);
	Biquad<IQ<24>, IQ<27>> refused;
	VHAL_CHECK(refused.Set(BiquadDesign<IQ<24>, IQ<27>>().LowPass().CutoffHz(10.0).SampleHz(1000.0).Quality(lowQ)) == ResultStatus::ok);
	BiquadDesign<IQ<24>, IQ<27>, BiquadShape::Peaking> peak =
		BiquadDesign<IQ<24>, IQ<27>>().Peaking().CutoffHz(200.0).SampleHz(1000.0).Quality(0.25).GainDb(20.0);
	VHAL_CHECK(!peak.Fits());
	VHAL_CHECK(refused.Set(peak) == ResultStatus::outOfRange);

	bool same = true;
	for (int step = 0; step < samples; ++step) {
		IQ<24> input = IQ<24>::FromFloat(static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 3.0 * step / 1000.0)));
		if (kept.Process(input).raw != refused.Process(input).raw) {
			same = false;
		}
	}
	VHAL_CHECK(same);

	Biquad<float> floatPeak;
	VHAL_CHECK(floatPeak.Set(BiquadDesign<float>().Peaking().CutoffHz(200.0).SampleHz(1000.0).Quality(0.25).GainDb(20.0)) == ResultStatus::ok);

	// The same design with IQ<24> coefficients fits (limit 51.2), and its section runs.
	BiquadDesign<IQ<24>, IQ<24>, BiquadShape::Peaking> peak24 =
		BiquadDesign<IQ<24>, IQ<24>>().Peaking().CutoffHz(200.0).SampleHz(1000.0).Quality(0.25).GainDb(20.0);
	Biquad<IQ<24>, IQ<24>> fits24;
	VHAL_CHECK(peak24.Fits());
	VHAL_CHECK(fits24.Set(peak24) == ResultStatus::ok);
	IQ<24> response = fits24.Process(IQ<24>::FromFloat(0.5f));
	VHAL_CHECK(response.raw != 0);
}


void CheckResetClearsNan() {
	// A NaN input makes the state of a floating-point section NaN for every later output. Reset clears the state, so the output after it is the
	// output of a new filter.
	Biquad<float> filter;
	SetShape<float>(filter, BiquadShape::LowPass, 10.0, 1000.0, lowQ, 0.0);
	filter.Process(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(std::isnan(filter.Process(0.0f)));
	filter.Reset();

	Biquad<float> fresh;
	SetShape<float>(fresh, BiquadShape::LowPass, 10.0, 1000.0, lowQ, 0.0);
	bool same = true;
	for (int step = 0; step < 100; ++step) {
		float input = static_cast<float>(std::sin(0.1 * step));
		if (filter.Process(input) != fresh.Process(input)) {
			same = false;
		}
	}
	VHAL_CHECK(same);
}


void CheckFixedResetClearsNan() {
	// The constant notch of CheckFixedAndRunTimeAgainstDouble: a NaN stays in its state until Reset, and after Reset the output is that of a
	// new section, bit for bit.
	FixedNotch used;
	used.Process(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(std::isnan(used.Process(0.0f)));
	used.Reset();

	FixedNotch fresh;
	bool same = true;
	for (int step = 0; step < 200; ++step) {
		float input = static_cast<float>(std::sin(0.3 * step));
		if (used.Process(input) != fresh.Process(input)) {
			same = false;
		}
	}
	VHAL_CHECK(same);
}


void CheckSquareWaveAgainstDouble() {
	// Q = 2 at 10 Hz with a 10 Hz square wave of amplitude 1: the fundamental sits at the resonance, so the output reaches about 2.5.
	// The IQ<24> section is compared with the double section of the same design sample by sample. Bound 1e-3.
	Biquad<double> reference;
	SetShape<double>(reference, BiquadShape::LowPass, 10.0, 1000.0, 2.0, 0.0);
	Biquad<IQ<24>, IQ<27>> fixedPoint;
	SetShape<IQ<24>, IQ<27>>(fixedPoint, BiquadShape::LowPass, 10.0, 1000.0, 2.0, 0.0);
	double worst = 0.0;
	for (int step = 0; step < 1000; ++step) {
		IQ<24> input = IQ<24>::FromFloat(((step / 50) % 2) == 0 ? 1.0f : -1.0f);
		double expected = reference.Process(static_cast<double>(input.ToFloat()));
		double actual = static_cast<double>(fixedPoint.Process(input).ToFloat());
		worst = std::max(worst, std::fabs(actual - expected));
	}
	VHAL_CHECK(worst <= 1e-3);
}


}


int main() {
	CheckFloatAgainstCookbook();
	CheckDoubleAgainstCookbook();
	CheckGainsAtCutoff();
	CheckLowPassStepFinalValue();
	CheckLowPassStepOvershoot();
	CheckFixedAndRunTimeAgainstDouble();
	CheckNotchRemovesResonance();
	CheckIq24AgainstDouble();
	CheckIq20Coefficients27AgainstDouble();
	CheckIqShapesAgainstDouble();
	CheckSquareWaveAgainstDouble();
	CheckRunTimeRefusalKeepsCoefficients();
	CheckResetClearsNan();
	CheckFixedResetClearsNan();
	return VhalCheck::Finish("TestBiquad");
}
