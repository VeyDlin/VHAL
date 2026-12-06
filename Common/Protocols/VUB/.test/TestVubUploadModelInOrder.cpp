#include "UploadModel.h"

using namespace VUB;

// The randomised model of an upload over a line that keeps order. An upload's requester sends its data from a generated source, and the
// responder receives it into a sink. The line drops, duplicates and delays packets. Each seed runs to its end, and the oracle checks what the
// transfer did: it ends on the sink and on the requester, and the sink holds the source's data, or the sink got an error. No part is written
// twice. A run is fixed by its seed, so it repeats exactly.


// Two thousand seeds of each requester: the window of 16 and of 32, on a link that keeps order.
void TestUploadModelInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckSeed<UploadRequester16>(seed, false);
		} else {
			CheckSeed<UploadRequester32>(seed, false);
		}
	}
}


// Two thousand seeds of each requester on a link that keeps order, with the responder's ticket paused at a random point for a random time. The
// oracle is the same as without a pause: the requester ends, the sink ends when the responder took the request, and an ok transfer holds the data.
void TestUploadModelPausesInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckPausedSeed<UploadRequester16>(seed, false);
		} else {
			CheckPausedSeed<UploadRequester32>(seed, false);
		}
	}
}


int main() {
	TestUploadModelInOrderLinks();
	TestUploadModelPausesInOrderLinks();
	return SimFinish("TestVubUploadModelInOrder");
}
