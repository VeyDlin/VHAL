#include <VHAL.h>
#include <Utilities/Math/Filter/MovingAverage.h>
#include <VhalCheck.h>
#include <cmath>
#include <limits>
#include <cstdint>
#include <deque>


// Host tests of the moving average. For IQ<16> the output is compared with the exact mean of the raw window, rounded half away from zero
// (the double sum is exact for these window sizes). For float the drift of the running sum is measured against a recomputed window.


namespace {


class Lcg {
public:
	float Next() {
		state = state * 1664525u + 1013904223u;
		return static_cast<float>(state >> 8) / 8388608.0f - 1.0f;
	}

private:
	std::uint32_t state = 777u;
};


template<std::size_t Count>
void CheckIqExact() {
	MovingAverage<IQ<16>, Count> average;
	std::deque<std::int64_t> window(Count, 0);
	Lcg lcg;
	bool allEqual = true;
	for (int step = 0; step < 5000; ++step) {
		IQ<16> input = IQ<16>::FromFloat(lcg.Next());
		window.pop_front();
		window.push_back(static_cast<std::int64_t>(input.raw));
		std::int64_t sum = 0;
		for (std::int64_t value : window) {
			sum += value;
		}
		std::int64_t expected = static_cast<std::int64_t>(std::round(static_cast<double>(sum) / static_cast<double>(Count)));
		std::int64_t actual = static_cast<std::int64_t>(average.Process(input).raw);
		if (actual != expected) {
			allEqual = false;
		}
	}
	VHAL_CHECK(allEqual);
}


void CheckFloatDrift() {
	// Count = 8, 10^6 samples. The bound 1e-5 is the design's estimate; the running sum's rounding is a random walk of about 1000 steps
	// of 1.2e-7 each, which is about 1e-5 in the mean. The measured value is reported, not widened.
	MovingAverage<float, 8> average;
	std::deque<double> window(8, 0.0);
	Lcg lcg;
	double worst = 0.0;
	float output = 0.0f;
	for (int step = 0; step < 1000000; ++step) {
		float input = lcg.Next();
		window.pop_front();
		window.push_back(static_cast<double>(input));
		output = average.Process(input);
		double sum = 0.0;
		for (double value : window) {
			sum += value;
		}
		double drift = std::fabs(static_cast<double>(output) - sum / 8.0);
		if (drift > worst) {
			worst = drift;
		}
	}
	VHAL_CHECK(worst <= 1e-5);
}


void CheckResetClearsNan() {
	// A NaN enters the running sum and stays there for Count samples; Reset clears the window and the sum, so the output after it is
	// the output of a new average.
	MovingAverage<float, 4> average;
	average.Process(std::numeric_limits<float>::quiet_NaN());
	VHAL_CHECK(std::isnan(average.Process(1.0f)));
	average.Reset();

	MovingAverage<float, 4> fresh;
	bool same = true;
	for (int step = 0; step < 20; ++step) {
		float input = static_cast<float>(step) * 0.25f;
		if (average.Process(input) != fresh.Process(input)) {
			same = false;
		}
	}
	VHAL_CHECK(same);
}


}


int main() {
	CheckIqExact<2>();
	CheckIqExact<8>();
	CheckIqExact<64>();
	CheckFloatDrift();
	CheckResetClearsNan();
	return VhalCheck::Finish("TestMovingAverage");
}
