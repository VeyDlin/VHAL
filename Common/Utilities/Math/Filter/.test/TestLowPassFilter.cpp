#include <VHAL.h>
#include <Utilities/Math/Filter/LowPassFilter.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the first-order low-pass filter: the step response against the closed form, and the default constructor, which
// has a time constant of 10 samples.


namespace {


void CheckStepResponse() {
	LowPassFilter<float> filter(10.0f, 1.0f);
	double alpha = 10.0 / 11.0;
	for (int step = 1; step <= 30; ++step) {
		filter.Set(1.0f).Resolve();
		double expected = 1.0 - std::pow(alpha, step);
		bool near = std::fabs(filter.Get() - expected) <= 1e-5;
		VHAL_CHECK(near);
		if (!near) {
			return;
		}
	}
}


void CheckDefaultConstructor() {
	LowPassFilter<float> filter;
	for (int step = 0; step < 300; ++step) {
		filter.Set(10.0f).Resolve();
	}
	VHAL_CHECK_NEAR(filter.Get(), 10.0, 1e-3);
}


// Prime sets the state: a filter primed at 5 and fed 5 holds 5, with no step from zero.
void CheckPrimeHoldsTheValue() {
	LowPassFilter<float> filter(10.0f, 1.0f);
	filter.Prime(5.0f);
	VHAL_CHECK(filter.Get() == 5.0f);
	filter.Set(5.0f).Resolve();
	VHAL_CHECK_NEAR(filter.Get(), 5.0, 1e-6);
}


// Prime moves the state the way a step does: from 5, a zero input decays by the pole 10 / 11.
void CheckPrimeDecaysFromTheValue() {
	LowPassFilter<float> filter(10.0f, 1.0f);
	filter.Prime(5.0f);
	filter.Set(0.0f).Resolve();
	VHAL_CHECK_NEAR(filter.Get(), 5.0 * 10.0 / 11.0, 1e-5);
}


}


int main() {
	CheckStepResponse();
	CheckDefaultConstructor();
	CheckPrimeHoldsTheValue();
	CheckPrimeDecaysFromTheValue();
	return VhalCheck::Finish("TestLowPassFilter");
}
