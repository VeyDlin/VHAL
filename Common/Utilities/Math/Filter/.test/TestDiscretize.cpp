#include <VHAL.h>
#include <Utilities/Math/Filter/Discretize.h>
#include <VhalCheck.h>
#include <cmath>
#include <complex>
#include <numbers>


// Host tests of the discretization helpers: the pre-warp against the tangent, and the Tustin first-order design against its analogue
// prototype H(s) = (b0 + b1 s) / (a0 + a1 s), s measured in units of the cut-off.


namespace {


using Complex = std::complex<double>;


// The response of the digital first-order section at frequency f.
Complex SectionResponse(const Discretize::FirstOrderCoefficients<double>& c, double frequency, double rate) {
	Complex z1 = std::polar(1.0, -2.0 * std::numbers::pi * frequency / rate);
	return (c.b0 + c.b1 * z1) / (1.0 + c.a1 * z1);
}


// The analogue prototype at frequency f, with the pre-warped ratio x = tan(pi f / fs) / tan(pi f0 / fs).
Complex PrototypeResponse(double b0, double b1, double a0, double a1, double frequency, double cutoff, double rate) {
	double x = std::tan(std::numbers::pi * frequency / rate) / std::tan(std::numbers::pi * cutoff / rate);
	Complex s(0.0, x);
	return (b0 + b1 * s) / (a0 + a1 * s);
}


Discretize::FirstOrderCoefficients<double> Design(double b0, double b1, double a0, double a1, double cutoff, double rate) {
	return Discretize::TustinFirstOrder<double>(b0, b1, a0, a1, Discretize::Prewarp(cutoff, rate));
}


void CheckPrewarpMatchesTangent() {
	// The pre-warp is the tangent of pi f0 / fs; float error is 4e-7 relative in the constant's range, bound 2e-6.
	double expected = std::tan(std::numbers::pi * 0.1);
	float value = Discretize::Prewarp(100.0f, 1000.0f);
	VHAL_CHECK(std::fabs(static_cast<double>(value) - expected) <= 2e-6 * expected);
}


void CheckPrewarpAtCompileTime() {
	constexpr double value = Discretize::Prewarp(100.0, 1000.0);
	VHAL_CHECK(std::fabs(value - std::tan(std::numbers::pi * 0.1)) <= 1e-13);
}


void CheckLowPassPrototype() {
	// H(s) = 1 / (1 + s): DC gain 1, |H| = 1 / sqrt(2) at the cut-off, and the whole response against the prototype.
	Discretize::FirstOrderCoefficients<double> section = Design(1.0, 0.0, 1.0, 1.0, 50.0, 1000.0);
	VHAL_CHECK(std::fabs(std::abs(SectionResponse(section, 0.0, 1000.0)) - 1.0) <= 1e-12);
	VHAL_CHECK(std::fabs(std::abs(SectionResponse(section, 50.0, 1000.0)) - 1.0 / std::sqrt(2.0)) <= 1e-12);
	for (double frequency : {5.0, 50.0, 150.0}) {
		Complex digital = SectionResponse(section, frequency, 1000.0);
		Complex analogue = PrototypeResponse(1.0, 0.0, 1.0, 1.0, frequency, 50.0, 1000.0);
		VHAL_CHECK(std::abs(digital - analogue) <= 1e-12);
	}
}


void CheckGeneralPrototype() {
	// H(s) = (2 + 0.5 s) / (1 + 3 s): the whole response against the prototype at 0.1, 1 and 3 times the cut-off.
	Discretize::FirstOrderCoefficients<double> section = Design(2.0, 0.5, 1.0, 3.0, 50.0, 1000.0);
	for (double frequency : {5.0, 50.0, 150.0}) {
		Complex digital = SectionResponse(section, frequency, 1000.0);
		Complex analogue = PrototypeResponse(2.0, 0.5, 1.0, 3.0, frequency, 50.0, 1000.0);
		VHAL_CHECK(std::abs(digital - analogue) <= 1e-12);
	}
}


void CheckFloatDesignAgainstDouble() {
	// The float design rounds its coefficients to float; the response is within 1e-5 of the double design.
	Discretize::FirstOrderCoefficients<float> single = Discretize::TustinFirstOrder<float>(
		2.0f,
		0.5f,
		1.0f,
		3.0f,
		Discretize::Prewarp(50.0f, 1000.0f));
	Discretize::FirstOrderCoefficients<double> precise = Design(2.0, 0.5, 1.0, 3.0, 50.0, 1000.0);
	Discretize::FirstOrderCoefficients<double> fromFloat;
	fromFloat.b0 = static_cast<double>(single.b0);
	fromFloat.b1 = static_cast<double>(single.b1);
	fromFloat.a1 = static_cast<double>(single.a1);
	VHAL_CHECK(std::abs(SectionResponse(fromFloat, 50.0, 1000.0) - SectionResponse(precise, 50.0, 1000.0)) <= 1e-5);
}


}


int main() {
	CheckPrewarpMatchesTangent();
	CheckPrewarpAtCompileTime();
	CheckLowPassPrototype();
	CheckGeneralPrototype();
	CheckFloatDesignAgainstDouble();
	return VhalCheck::Finish("TestDiscretize");
}
