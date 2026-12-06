#include "UploadModel.h"

using namespace VUB;

// The randomised model of an upload with the transfer CRC: the requesters and the responder have TransferCrc, and the same oracle as the plain
// upload model. The requester has no CRC of its source, so it reads the source to its end before the END. The responder reads back the parts
// that did not come in order, from its sink. Each seed runs to its end, and a run is fixed by its seed, so it repeats exactly.


using UploadResponderCrc = VUB::RequestsOf<UploadCommands, UploadResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true}>;

using UploadRequester16Crc = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>;
using UploadRequester16CrcReorder = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .reorders = true, .transferCrc = true}>;
using UploadRequester32Crc = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 32, .transferCrc = true}>;
using UploadRequester32CrcReorder = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 32, .reorders = true, .transferCrc = true}>;


// The oracle of a seed with the transfer CRC: the same checks as CheckPlan in UploadModel.h, on the CRC responder.
template<typename RequesterT>
inline void CheckCrcPlan(const RunPlan& plan, bool reorders) {
	RunResult result = RunUploadModel<RequesterT, UploadResponderCrc>(plan, reorders, 0, 120000, 50);
	SIM_EXPECT(result.requesterEnded);
	if (result.reached) {
		SIM_EXPECT(result.ended);
	} else {
		SIM_EXPECT(!result.ended);
		SIM_EXPECT(result.sinkCalls == 0);
		SIM_EXPECT(result.requesterResult != ResultStatus::ok);
	}

	SIM_EXPECT(result.writesOnce);
	if (result.finalResult == ResultStatus::ok) {
		SIM_EXPECT(result.allRight);
	}
}


template<typename RequesterT>
inline void CheckCrcSeed(uint32 seed, bool reorders) {
	CheckCrcPlan<RequesterT>(PlanOf(seed), reorders);
}


// Two thousand seeds of each requester: the window of 16 and of 32, on a link that keeps order.
void TestUploadModelCrcInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckCrcSeed<UploadRequester16Crc>(seed, false);
		} else {
			CheckCrcSeed<UploadRequester32Crc>(seed, false);
		}
	}
}


// Two thousand seeds of each requester: the window of 16 and of 32, on a link that reorders.
void TestUploadModelCrcReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckCrcSeed<UploadRequester16CrcReorder>(seed, true);
		} else {
			CheckCrcSeed<UploadRequester32CrcReorder>(seed, true);
		}
	}
}


// A clean line (no drops, duplicates or delays, and a sink that is never busy) must end ok with the data right. The oracle of the seeds above
// does not require ok, so this run keeps a CRC that always fails from passing unnoticed.
void TestUploadModelCrcCleanLinksEndOk() {
	for (uint32 seed = 1; seed <= 200; seed++) {
		RunPlan plan = PlanOf(seed);
		plan.dropPercent = 0;
		plan.dupPercent = 0;
		plan.maxDelayMs = 0;
		RunResult result = RunUploadModel<UploadRequester16Crc, UploadResponderCrc>(plan, false, 2, 120000, 50);
		SIM_EXPECT(result.ended);
		SIM_EXPECT(result.finalResult == ResultStatus::ok);
		SIM_EXPECT(result.allRight);
		SIM_EXPECT(result.writesOnce);
	}
}


int main() {
	TestUploadModelCrcInOrderLinks();
	TestUploadModelCrcReorderingLinks();
	TestUploadModelCrcCleanLinksEndOk();
	return SimFinish("TestVubUploadModelCrc");
}
