#include <VHAL.h>
#include <Utilities/Math/Signal/BurstFiring.h>
#include <VhalCheck.h>


// Host tests of the burst firing with 40 half-cycles: the on-count of each window is 2 round(duty * 20), which is even, and the on-run is
// one contiguous run from the window start, so the load starts and ends on the same polarity.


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


void CheckIqCountsEqualFloat() {
	const float duties[] = {0.0f, 0.25f, 0.5f, 0.333f, 0.9f, 1.0f};
	bool same = true;
	for (float duty : duties) {
		BurstFiring<float, 40> reference;
		BurstFiring<IQ<16>, 40> fixedPoint;
		int referenceCount = 0;
		int fixedCount = 0;
		for (int tick = 0; tick < 40; ++tick) {
			if (reference.Tick(duty)) {
				++referenceCount;
			}
			if (fixedPoint.Tick(IQ<16>::FromFloat(duty))) {
				++fixedCount;
			}
		}
		if (referenceCount != fixedCount) {
			same = false;
		}
	}
	VHAL_CHECK(same);
}


}


int main() {
	CheckWholeCycleCounts();
	CheckIqCountsEqualFloat();
	return VhalCheck::Finish("TestBurstFiring");
}
