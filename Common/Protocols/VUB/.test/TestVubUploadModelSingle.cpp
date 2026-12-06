#include "UploadModel.h"

using namespace VUB;

// The single runs of the upload model: a one-mebibyte upload, a busy sink, a silent responder and a last part that is busy once. Each run
// has its own derived bound, stated next to its check.


// One mebibyte in 50-byte parts over a perfect line, with a responder window of 256 parts: the 20972 parts all come, each written once, and
// the done ask ends the upload with ok on both sides.
void TestOneMebibyteUploadArrives() {
	RunPlan plan{};
	plan.size = 1048576;
	plan.session = 199;
	RunResult result = RunUploadModel<UploadRequester16, UploadResponder256>(plan, false, 2, 200000, 50);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.requesterEnded);
	SIM_EXPECT(result.requesterResult == ResultStatus::ok);
	SIM_EXPECT(result.finalResult == ResultStatus::ok);
	SIM_EXPECT(result.allRight);
	SIM_EXPECT(result.writesOnce);
	SIM_EXPECT(result.parts == 20972);
}


// A sink busy nine times in ten: 2000 bytes over a perfect line, for seeds 1 to 200 (seed 177 among them). The receiver drops each busy part and
// asks again after its loss timeout, and the requester's deadline must not end a live upload: every upload ends ok with the source's data, and
// each part is written once.
void TestBusySinkUploadEndsOk() {
	for (uint32 seed = 1; seed <= 200; seed++) {
		RunPlan plan{};
		plan.size = 2000;
		plan.session = seed;
		RunResult result = RunUploadModel<UploadRequester16, UploadResponder>(plan, false, 1, 120000, 50);
		SIM_EXPECT(result.requesterEnded);
		SIM_EXPECT(result.ended);
		SIM_EXPECT(result.requesterResult == ResultStatus::ok);
		SIM_EXPECT(result.finalResult == ResultStatus::ok);
		SIM_EXPECT(result.allRight);
		SIM_EXPECT(result.writesOnce);
	}
}


// A responder that goes silent once it has asked: the requester sends no more and its deadline is all that ends the upload. The upload ends with
// timeout within two reply timeouts of the responder's last ask. Timeline in 1 ms steps: the responder's Receive is at step k, its ASK goes out
// at the Processes of k and k+1, and the responder is silent from k+2. The requester arms its deadline on the ask it takes (2 s after that, by
// the two-reply-timeout rule), so the final comes by 2000 ms after the silence, plus the steps of the ask's delivery.
void TestSilentResponderEndsUpload() {
	RunPlan plan{};
	plan.size = 2000;
	plan.session = 77;
	RunResult result = RunUploadModel<UploadRequester16, UploadResponder>(plan, false, 2, 120000, 50, true);
	SIM_EXPECT(result.requesterEnded);
	SIM_EXPECT(result.requesterResult == ResultStatus::timeout);
	SIM_EXPECT(result.steps <= result.silentFromMs + 2 * 1000u + 4);
}


// The last part of a 2000-byte upload is busy once. No later part follows it, so the receiver's loss timeout must ask for it again after one
// reply timeout (1000 ms), not after the responder's TicketTimeoutMs (10000 ms). The upload ends ok well before the ticket's timeout would pass.
void TestLastPartBusyAsksAfterReplyTimeout() {
	RunPlan plan{};
	plan.size = 2000;
	plan.session = 5;
	RunResult result = RunUploadModel<UploadRequester16, UploadResponder>(plan, false, 3, 120000, 50);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.requesterResult == ResultStatus::ok);
	SIM_EXPECT(result.finalResult == ResultStatus::ok);
	SIM_EXPECT(result.allRight);
	SIM_EXPECT(result.writesOnce);
	SIM_EXPECT(result.steps < 10000u);
}


// A pause of the responder that outlasts the requester's idle limit (two reply timeouts): the responder is paused 10 ms into a 200000-byte
// upload, which takes far longer than that, for 5000 ms. The requester's deadline ends the upload with timeout, and the requester sends no more
// parts. After the resume, the responder's asks get no answer, so its StallAsks ends the transfer with timeout.
void TestUploadPauseLongerThanRequesterIdleLimitEndsWithStallAsks() {
	RunPlan plan{};
	plan.size = 200000;
	plan.session = 78;
	plan.pauseAtMs = 10;
	plan.pauseMs = 5000;
	RunResult result = RunUploadModel<UploadRequester16, UploadResponder>(plan, false, 0, 120000, 50);
	SIM_EXPECT(result.requesterEnded);
	SIM_EXPECT(result.requesterResult == ResultStatus::timeout);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.finalResult == ResultStatus::timeout);
	SIM_EXPECT(result.writesOnce);
}


int main() {
	TestOneMebibyteUploadArrives();
	TestBusySinkUploadEndsOk();
	TestSilentResponderEndsUpload();
	TestLastPartBusyAsksAfterReplyTimeout();
	TestUploadPauseLongerThanRequesterIdleLimitEndsWithStallAsks();
	return SimFinish("TestVubUploadModelSingle");
}
