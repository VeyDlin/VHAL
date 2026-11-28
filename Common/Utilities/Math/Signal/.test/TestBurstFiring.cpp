#include <VHAL.h>
#include <Utilities/Math/Signal/BurstFiring.h>
#include <VhalCheck.h>
#include <cmath>


// Host tests of the burst firing with 40 half-cycles: the on-count of each window is 2 round(duty * 20), which is even, and the on-run is
// one contiguous run from the window start, so the positive and the negative half-cycles are equal in number and the load carries no DC.


namespace {


void CheckWholeCycleCounts() {
	const float duties[] = {0.0f, 0.25f, 0.5f, 0.333f, 0.9f, 1.0f};
	const int expected[] = {0, 10, 20, 14, 36, 40};
	for (int index = 0; index < 6; ++index) {
		BurstFiring<float, 40> output;
		for (int windowIndex = 0; windowIndex < 2; ++windowIndex) {
			int count = 0;
			bool ended = false;
			bool contiguous = true;
			for (int tick = 0; tick < 40; ++tick) {
				bool on = output.Tick(duties[index]);
				if (on) {
					if (ended) {
						contiguous = false;
					}
					++count;
				} else if (count > 0) {
					ended = true;
				}
			}
			VHAL_CHECK(count == expected[index]);
			VHAL_CHECK(count % 2 == 0);
			VHAL_CHECK(contiguous);
		}
	}
}


// The on-count of a window for a duty in double: 2 round(duty * 20), ties up, which is the closed form of the whole-cycle window.
void CheckIqCountsAgainstClosedForm() {
	const float duties[] = {0.0f, 0.25f, 0.5f, 0.333f, 0.9f, 1.0f};
	bool same = true;
	for (float duty : duties) {
		BurstFiring<IQ<16>, 40> fixedPoint;
		int fixedCount = 0;
		for (int tick = 0; tick < 40; ++tick) {
			if (fixedPoint.Tick(IQ<16>::FromFloat(duty))) {
				++fixedCount;
			}
		}
		int expectedCount = 2 * static_cast<int>(std::floor(static_cast<double>(IQ<16>::FromFloat(duty).ToFloat()) * 20.0 + 0.5));
		if (fixedCount != expectedCount) {
			same = false;
		}
	}
	VHAL_CHECK(same);
}


}


int main() {
	CheckWholeCycleCounts();
	CheckIqCountsAgainstClosedForm();
	return VhalCheck::Finish("TestBurstFiring");
}
