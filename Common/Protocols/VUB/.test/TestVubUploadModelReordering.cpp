#include "UploadModel.h"

using namespace VUB;

// The randomised model of an upload over a link that reorders: the same oracle as the in-order chain, with each packet free to overtake
// the packets sent before it. A run is fixed by its seed, so it repeats exactly.


// Two thousand seeds of each requester: the window of 16 and of 32, on a link that reorders.
void TestUploadModelReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckSeed<UploadRequester16Reorder>(seed, true);
		} else {
			CheckSeed<UploadRequester32Reorder>(seed, true);
		}
	}
}


int main() {
	TestUploadModelReorderingLinks();
	return SimFinish("TestVubUploadModelReordering");
}
