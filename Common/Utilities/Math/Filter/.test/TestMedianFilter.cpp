#include <VHAL.h>
#include <Utilities/Math/Filter/MedianFilter.h>
#include <VhalCheck.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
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


// The order of the reference: a NaN is above every number, as in the filter.
bool NanLast(float first, float second) {
	if (std::isnan(second)) {
		return !std::isnan(first);
	}
	if (std::isnan(first)) {
		return false;
	}
	return first < second;
}


void CheckNanWithSlots() {
	// Window of three, starting at zero. Hand-computed windows (ring order in brackets, then the sorted values):
	//   NaN: [NaN 0 0] sorted {0, 0, NaN}, median 0
	//   1:   [NaN 1 0] sorted {0, 1, NaN}, median 1
	//   2:   [NaN 1 2] sorted {1, 2, NaN}, median 2
	//   3:   [3 1 2]   sorted {1, 2, 3},   median 2, the NaN left with its slot
	//   4:   [3 4 2]   sorted {2, 3, 4},   median 3
	const float nan = std::numeric_limits<float>::quiet_NaN();
	MedianFilter<float, 3> filter;
	VHAL_CHECK(filter.Process(nan) == 0.0f);
	VHAL_CHECK(filter.Process(1.0f) == 1.0f);
	VHAL_CHECK(filter.Process(2.0f) == 2.0f);
	VHAL_CHECK(filter.Process(3.0f) == 2.0f);
	VHAL_CHECK(filter.Process(4.0f) == 3.0f);

	// Two NaN in a window of three: the middle is NaN until one of them leaves.
	//   NaN: [NaN 0 0]   median 0
	//   NaN: [NaN NaN 0] sorted {0, NaN, NaN}, median NaN
	//   1:   [NaN NaN 1] sorted {1, NaN, NaN}, median NaN
	//   2:   [2 NaN 1]   sorted {1, 2, NaN},   median 2
	MedianFilter<float, 3> pair;
	VHAL_CHECK(pair.Process(nan) == 0.0f);
	VHAL_CHECK(std::isnan(pair.Process(nan)));
	VHAL_CHECK(std::isnan(pair.Process(1.0f)));
	VHAL_CHECK(pair.Process(2.0f) == 2.0f);
}


void CheckAgainstSortedWindowWithNan() {
	// Every fifth input is a NaN. The reference sorts a copy of the window with the same order, at every sample.
	const float nan = std::numeric_limits<float>::quiet_NaN();
	MedianFilter<float, 7> filter;
	std::vector<float> window(7, 0.0f);
	Lcg lcg;
	bool allEqual = true;
	for (int step = 0; step < 10000; ++step) {
		float input = step % 5 == 0 ? nan : lcg.Next();
		window.erase(window.begin());
		window.push_back(input);
		std::vector<float> sorted = window;
		std::sort(sorted.begin(), sorted.end(), NanLast);
		float expected = sorted[3];
		float actual = filter.Process(input);
		bool bothNan = std::isnan(expected) && std::isnan(actual);
		if (!bothNan && !(actual == expected)) {
			allEqual = false;
		}
	}
	VHAL_CHECK(allEqual);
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
	CheckNanWithSlots();
	CheckAgainstSortedWindowWithNan();
	CheckRemovesSpike();
	return VhalCheck::Finish("TestMedianFilter");
}
