#include <VhalCheck.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Math/FFT/LatestSamples.h>


// The LatestSamples windows above the 16-bit capacity of the queue modes: 65536 and 131072 samples, filled and read on the host. A
// value up to 131081 is exact in float, so a misplaced or torn sample shows as a wrong value.


namespace {


void WindowOf65536() {
	static LatestSamples<float, 65536> latest;
	VHAL_CHECK(latest[0] == 0.0f);
	VHAL_CHECK(latest[65535] == 0.0f);

	for (uint32 index = 0; index < 65536; index++) {
		latest.Push(static_cast<float>(index));
	}
	VHAL_CHECK(latest[0] == 0.0f);
	VHAL_CHECK(latest[1] == 1.0f);
	VHAL_CHECK(latest[32768] == 32768.0f);
	VHAL_CHECK(latest[65535] == 65535.0f);

	for (uint32 index = 0; index < 10; index++) {
		latest.Push(static_cast<float>(65536 + index));
	}
	VHAL_CHECK(latest[0] == 10.0f);
	VHAL_CHECK(latest[65535] == 65545.0f);
}


void WindowOf131072() {
	static LatestSamples<float, 131072> latest;
	VHAL_CHECK(latest[0] == 0.0f);
	VHAL_CHECK(latest[131071] == 0.0f);

	for (uint32 index = 0; index < 131072; index++) {
		latest.Push(static_cast<float>(index));
	}
	VHAL_CHECK(latest[0] == 0.0f);
	VHAL_CHECK(latest[1] == 1.0f);
	VHAL_CHECK(latest[65536] == 65536.0f);
	VHAL_CHECK(latest[131071] == 131071.0f);

	for (uint32 index = 0; index < 10; index++) {
		latest.Push(static_cast<float>(131072 + index));
	}
	VHAL_CHECK(latest[0] == 10.0f);
	VHAL_CHECK(latest[131071] == 131081.0f);
}


}


int main() {
	WindowOf65536();
	WindowOf131072();

	return VhalCheck::Finish("TestLatestLarge");
}
