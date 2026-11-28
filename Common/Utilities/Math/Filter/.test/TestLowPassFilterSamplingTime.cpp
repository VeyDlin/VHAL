#include <VHAL.h>
#include <Utilities/Math/Filter/LowPassFilter.h>
#include <VhalCheck.h>
#include <cmath>


// Host test of LowPassFilter::SetSamplingTime: after the sampling time changes, the filter keeps its cut-off frequency, so the time
// constant is frequencyTime / samplingTime in the new samples. The step response from the state reached before the change is the
// closed form 1 - alpha^k (1 - y0) with alpha = tau / (tau + 1) and tau = 0.01 / 0.0005 = 20 samples.


namespace {


void CheckStepAfterSamplingTimeChange() {
	LowPassFilter<float> filter(0.01f, 0.001f);
	for (int step = 0; step < 5; ++step) {
		filter.Set(1.0f).Resolve();
	}
	double y0 = filter.Get();

	filter.SetSamplingTime(0.0005f);
	double alpha = 20.0 / 21.0;
	for (int step = 1; step <= 20; ++step) {
		filter.Set(1.0f).Resolve();
		double expected = 1.0 - std::pow(alpha, step) * (1.0 - y0);
		bool near = std::fabs(filter.Get() - expected) <= 1e-5;
		VHAL_CHECK(near);
		if (!near) {
			return;
		}
	}
}


}


int main() {
	CheckStepAfterSamplingTimeChange();
	return VhalCheck::Finish("TestLowPassFilterSamplingTime");
}
