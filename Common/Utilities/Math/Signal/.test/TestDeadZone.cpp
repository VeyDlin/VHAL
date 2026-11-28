#include <VHAL.h>
#include <Utilities/Math/Signal/DeadZone.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>


// Host tests of the dead zone: the closed form of the symmetric and the asymmetric window on a grid, the continuity at both edges, the
// IQ form against the float form, and the constant evaluation. The bound for float is 1e-6: the subtractions are exact to a few ulp of
// the values here.


namespace {


float ExpectedDeadZone(float value, float lower, float upper) {
	if (value > upper) {
		return value - upper;
	}
	if (value < lower) {
		return value - lower;
	}
	return 0.0f;
}


void CheckSymmetricGrid() {
	float worst = 0.0f;
	for (int step = -200; step <= 200; ++step) {
		float x = static_cast<float>(step) * 0.01f;
		float actual = DeadZone<float>(x, -0.5f, 0.5f);
		float expected = std::copysign(std::max(std::fabs(x) - 0.5f, 0.0f), x);
		worst = std::max(worst, std::fabs(actual - expected));
	}
	VHAL_CHECK(worst <= 1e-6f);
}


void CheckAsymmetricGrid() {
	float worst = 0.0f;
	for (int step = -300; step <= 300; ++step) {
		float x = static_cast<float>(step) * 0.01f;
		float actual = DeadZone<float>(x, -0.2f, 1.0f);
		worst = std::max(worst, std::fabs(actual - ExpectedDeadZone(x, -0.2f, 1.0f)));
	}
	VHAL_CHECK(worst <= 1e-6f);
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


void CheckIqAgainstFloat() {
	// IQ<16> bounds and inputs are the quantized values; the output is compared with the float form of the same quantized values.
	IQ<16> lower = IQ<16>::FromFloat(-0.5f);
	IQ<16> upper = IQ<16>::FromFloat(0.5f);
	bool same = true;
	for (int step = -200; step <= 200; ++step) {
		float x = static_cast<float>(step) * 0.01f;
		IQ<16> quantized = IQ<16>::FromFloat(x);
		float expected = ExpectedDeadZone(quantized.ToFloat(), lower.ToFloat(), upper.ToFloat());
		float actual = DeadZone<IQ<16>>(quantized, lower, upper).ToFloat();
		if (std::fabs(actual - expected) > 1e-6f) {
			same = false;
		}
	}
	VHAL_CHECK(same);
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
	CheckIqAgainstFloat();
	CheckConstantEvaluation();
	return VhalCheck::Finish("TestDeadZone");
}
