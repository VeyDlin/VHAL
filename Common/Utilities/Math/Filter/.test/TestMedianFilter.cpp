#include <VHAL.h>
#include <Utilities/Math/Filter/MedianFilter.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cstdint>
#include <vector>


// Host tests of the median filter. The reference is a sorted copy of the window, taken at every sample, so the comparison is exact for
// float and for IQ (the ordering of both is exact).


namespace {


// A fixed linear congruential generator; the values are in [-1, 1).
class Lcg {
public:
	float Next() {
		state = state * 1664525u + 1013904223u;
		return static_cast<float>(state >> 8) / 8388608.0f - 1.0f;
	}

private:
	std::uint32_t state = 12345u;
};


template<RealType T, std::size_t Count>
void CheckAgainstSortedWindow(int samples) {
	MedianFilter<T, Count> filter;
	std::vector<T> window(Count, T(0));
	Lcg lcg;
	bool allEqual = true;
	for (int step = 0; step < samples; ++step) {
		float value = lcg.Next();
		T input = RealFrom<T>(value);
		window.erase(window.begin());
		window.push_back(input);
		std::vector<T> sorted = window;
		std::sort(sorted.begin(), sorted.end());
		T expected = sorted[Count / 2];
		T actual = filter.Process(input);
		if (!(actual == expected)) {
			allEqual = false;
		}
	}
	VHAL_CHECK(allEqual);
}


template<std::size_t Count>
void CheckCount() {
	CheckAgainstSortedWindow<float, Count>(10000);
	CheckAgainstSortedWindow<IQ<16>, Count>(10000);
}


void CheckReset() {
	// A window of five samples filled with 2: the median of {2, 2, 2, 2, 0} is 2, of {2, 2, 2, 0, 0} is 2, of {2, 2, 0, 0, 0} is 0.
	MedianFilter<float, 5> filter;
	filter.Reset(2.0f);
	VHAL_CHECK(filter.Process(0.0f) == 2.0f);
	VHAL_CHECK(filter.Process(0.0f) == 2.0f);
	VHAL_CHECK(filter.Process(0.0f) == 0.0f);
}


void CheckRemovesSpike() {
	// A single large spike in a window of five does not reach the output.
	MedianFilter<float, 5> filter;
	float outputs[] = {1.0f, 1.0f, 1.0f, 100.0f, 1.0f, 1.0f, 1.0f};
	bool spikeAbsent = true;
	for (float input : outputs) {
		if (filter.Process(input) > 1.0f) {
			spikeAbsent = false;
		}
	}
	VHAL_CHECK(spikeAbsent);
}


}


int main() {
	CheckCount<1>();
	CheckCount<3>();
	CheckCount<5>();
	CheckCount<7>();
	CheckCount<15>();
	CheckReset();
	CheckRemovesSpike();
	return VhalCheck::Finish("TestMedianFilter");
}
