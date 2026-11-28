#include <VHAL.h>
#include <Utilities/Math/Signal/DeadZone.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>


// Host tests of the dead zone: the closed form of the symmetric and the asymmetric window on a grid, the continuity at both edges, the
// IQ form, and the constant evaluation. Every reference is the closed form in double, so a float or IQ result is compared with it. The
// bound for float is 1e-6: the inputs are exact in float and the subtractions here are exact to a few ulp of the values.


namespace {


double ExpectedDeadZone(double value, double lower, double upper) {
	if (value > upper) {
		return value - upper;
	}
	if (value < lower) {
		return value - lower;
	}
	return 0.0;
}


void CheckSymmetricGrid() {
	// The symmetric window of half-width 0.5 is sign(x) max(|x| - 0.5, 0), in double from the float input.
	double worst = 0.0;
	for (int step = -200; step <= 200; ++step) {
		float x = static_cast<float>(step) * 0.01f;
		double input = static_cast<double>(x);
		double actual = static_cast<double>(DeadZone<float>(x, -0.5f, 0.5f));
		double expected = std::copysign(std::max(std::fabs(input) - 0.5, 0.0), input);
		worst = std::max(worst, std::fabs(actual - expected));
	}
	VHAL_CHECK(worst <= 1e-6);
}


void CheckAsymmetricGrid() {
	double worst = 0.0;
	for (int step = -300; step <= 300; ++step) {
		float x = static_cast<float>(step) * 0.01f;
		double actual = static_cast<double>(DeadZone<float>(x, -0.2f, 1.0f));
		worst = std::max(worst, std::fabs(actual - ExpectedDeadZone(static_cast<double>(x), -0.2, 1.0)));
	}
	VHAL_CHECK(worst <= 1e-6);
}


void CheckContinuity() {
	// At each edge the output is 0, and a step of 1e-4 past the edge moves it by at most 1e-4.
	VHAL_CHECK(DeadZone<float>(0.5f, -0.5f, 0.5f) == 0.0f);
	VHAL_CHECK(std::fabs(DeadZone<float>(0.5001f, -0.5f, 0.5f)) <= 1e-4f + 1e-6f);
	VHAL_CHECK(DeadZone<float>(-0.5f, -0.5f, 0.5f) == 0.0f);
	VHAL_CHECK(std::fabs(DeadZone<float>(-0.5001f, -0.5f, 0.5f)) <= 1e-4f + 1e-6f);
	VHAL_CHECK(DeadZone<float>(1.0f, -0.2f, 1.0f) == 0.0f);
	VHAL_CHECK(DeadZone<float>(-0.2f, -0.2f, 1.0f) == 0.0f);
}


void CheckIqAgainstDouble() {
	// IQ<16> bounds and inputs are the quantized values; the output is compared with the double closed form of the same quantized values.
	// The subtractions of IQ<16> values are exact, so the bound is the output resolution of IQ<16>.
	IQ<16> lower = IQ<16>::FromFloat(-0.5f);
	IQ<16> upper = IQ<16>::FromFloat(0.5f);
	double worst = 0.0;
	for (int step = -200; step <= 200; ++step) {
		float x = static_cast<float>(step) * 0.01f;
		IQ<16> quantized = IQ<16>::FromFloat(x);
		double expected = ExpectedDeadZone(static_cast<double>(quantized.ToFloat()), static_cast<double>(lower.ToFloat()), static_cast<double>(upper.ToFloat()));
		double actual = static_cast<double>(DeadZone<IQ<16>>(quantized, lower, upper).ToFloat());
		worst = std::max(worst, std::fabs(actual - expected));
	}
	VHAL_CHECK(worst <= 1e-6);
}


void CheckConstantEvaluation() {
	constexpr float value = DeadZone<float>(0.75f, -0.5f, 0.5f);
	static_assert(value == 0.25f);
	VHAL_CHECK(value == 0.25f);
}


}


int main() {
	CheckSymmetricGrid();
	CheckAsymmetricGrid();
	CheckContinuity();
	CheckIqAgainstDouble();
	CheckConstantEvaluation();
	return VhalCheck::Finish("TestDeadZone");
}
