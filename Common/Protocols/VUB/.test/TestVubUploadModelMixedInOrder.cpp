#include "MixedUploadModel.h"

using namespace VUB;

// The mixed layer over a line that keeps order: two nodes, each with uploads and downloads in both directions, checked by CheckMixedSeed.


void TestMixedInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		CheckMixedSeed<false>(seed);
	}
}


int main() {
	TestMixedInOrderLinks();
	return SimFinish("TestVubUploadModelMixedInOrder");
}
