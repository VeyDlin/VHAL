#include "MixedUploadModel.h"

using namespace VUB;

// The mixed layer over a link that reorders: the same oracle as the in-order chain, checked by CheckMixedSeed.


void TestMixedReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		CheckMixedSeed<true>(seed);
	}
}


int main() {
	TestMixedReorderingLinks();
	return SimFinish("TestVubUploadModelMixedReordering");
}
