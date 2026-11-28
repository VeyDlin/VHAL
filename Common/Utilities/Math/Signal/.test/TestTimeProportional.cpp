#include <VHAL.h>
#include <Utilities/Math/Signal/TimeProportional.h>
#include <VhalCheck.h>


// Host tests of the time-proportional output with 100 ticks: the on-count of each window is round(duty * 100) exactly, the on-run is one
// contiguous run from the window start, a duty change takes effect at the next window start, and the IQ count equals the float count.


namespace {


// Runs one window and reports its on-count and whether its on-ticks form one run.
template<RealType T>
void RunWindow(TimeProportional<T, 100>& output, T duty, int& count, bool& contiguous) {
	count = 0;
	contiguous = true;
	bool ended = false;
	for (int tick = 0; tick < 100; ++tick) {
		bool on = output.Tick(duty);
		if (on) {
			if (ended) {
				contiguous = false;
			}
			++count;
		} else if (count > 0) {
			ended = true;
		}
	}
}


void CheckCountsAndRuns() {
	const float duties[] = {0.0f, 0.25f, 0.5f, 0.333f, 1.0f};
	const int expected[] = {0, 25, 50, 33, 100};
	for (int index = 0; index < 5; ++index) {
		TimeProportional<float, 100> output;
		for (int windowIndex = 0; windowIndex < 3; ++windowIndex) {
			int count = -1;
			bool contiguous = false;
			RunWindow<float>(output, duties[index], count, contiguous);
			VHAL_CHECK(count == expected[index]);
			VHAL_CHECK(contiguous);
		}
	}
}


void CheckDutyChangeAtWindowStart() {
	// Window 1 latches 0.25 (25 on-ticks) and window 2 latches 0.75 (75), though the duty changes in the middle of window 1.
	TimeProportional<float, 100> output;
	int count = 0;
	for (int tick = 0; tick < 100; ++tick) {
		float duty = tick < 50 ? 0.25f : 0.75f;
		if (output.Tick(duty)) {
			++count;
		}
	}
	VHAL_CHECK(count == 25);
	count = 0;
	for (int tick = 0; tick < 100; ++tick) {
		if (output.Tick(0.75f)) {
			++count;
		}
	}
	VHAL_CHECK(count == 75);
}


void CheckIqCountsEqualFloat() {
	const float duties[] = {0.0f, 0.25f, 0.5f, 0.333f, 0.75f, 1.0f};
	bool same = true;
	for (float duty : duties) {
		TimeProportional<float, 100> reference;
		TimeProportional<IQ<16>, 100> fixedPoint;
		int referenceCount = 0;
		int fixedCount = 0;
		for (int tick = 0; tick < 100; ++tick) {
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
	CheckCountsAndRuns();
	CheckDutyChangeAtWindowStart();
	CheckIqCountsEqualFloat();
	return VhalCheck::Finish("TestTimeProportional");
}
