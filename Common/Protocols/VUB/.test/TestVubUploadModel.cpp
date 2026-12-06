#include "SimCheck.h"
#include "TransferModel.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Protocols/VUB/TestKit/Random.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

using namespace VUB;

// The randomised model of an upload and of a mixed layer. An upload's requester sends its data from a generated source, and the responder
// receives it into a sink; a mixed layer runs both kinds at once in both directions, between two nodes that each request and serve. The line
// drops, duplicates and delays packets, and on a reordering link lets them overtake each other. Each seed runs to its end, and the oracle
// checks what every transfer did: it ends on the sink and on the requester, and the sink holds the source's data, or the sink got an error.
// No part is written twice. A run is fixed by its seed, so it repeats exactly.


enum class UploadCommand : uint8 {
	write = 0x42
};


enum class UploadStatus : uint8 {
	done = 0
};


struct UploadRequest {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<UploadRequest> {
	static consteval auto Layout() {
		return Fields<UploadRequest>()
			.Field<&UploadRequest::which>();
	}
};

}


using UploadCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<UploadCommand::write>()
			.Request<UploadRequest>()
			.Reply<UploadStatus>()
			.Upload()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using UploadTicket = VUB::Ticket<UploadCommands, UploadCommand::write>;


// The responder's handler keeps the ticket of the upload; the model receives the data on it after the Take that ran the handler.
inline UploadTicket heldUpload{};
inline bool uploadHeld = false;
inline std::size_t uploadFinals = 0;
inline ResultStatus uploadFinalResult = ResultStatus::notAvailable;


void OnUploadWrite(UploadTicket ticket, const UploadRequest& body) {
	(void)body;
	heldUpload = ticket;
	uploadHeld = true;
}


void OnUploadFinal(const VUB::Final<UploadStatus, VUB::NoBody>& reply) {
	uploadFinals++;
	uploadFinalResult = reply.result;
}


using UploadResponderHandlers = VUB::Handlers<VUB::On<UploadCommand::write, &OnUploadWrite>>;

using UploadResponder = VUB::RequestsOf<UploadCommands, UploadResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4}>;

// The responder of the one-mebibyte test, with a window of 256 parts.
using UploadResponder256 = VUB::RequestsOf<UploadCommands, UploadResponderHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 256}>;

// The requesters of the model: a window of 16 or 32 parts, on a link that keeps order or one that reorders.
using UploadRequester16 = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16}>;
using UploadRequester16Reorder = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .reorders = true}>;
using UploadRequester32 = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 32}>;
using UploadRequester32Reorder = VUB::RequestsOf<UploadCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 32, .reorders = true}>;


// A run's knobs, from its seed: the size of the data, the faults of the line, and the busy chance of the sink.
struct RunPlan {
	uint32 size = 0;
	uint32 dropPercent = 0;
	uint32 dupPercent = 0;
	uint32 maxDelayMs = 0;
	uint32 busyPercent = 0;
	uint32 session = 0;
};


RunPlan PlanOf(uint32 seed) {
	VUB::Random random(seed * 2654435761u + 1u);
	RunPlan plan{};
	plan.size = 1 + random.Below(1500);
	plan.dropPercent = random.Below(21);
	plan.dupPercent = random.Below(11);
	plan.maxDelayMs = random.Below(6);
	plan.busyPercent = random.Below(31);
	plan.session = random.Below(1000);
	return plan;
}


// The results of one model run, for the summary of the checks.
struct RunResult {
	bool ended = false;
	bool requesterEnded = false;
	bool reached = false;
	bool allRight = false;
	bool writesOnce = true;
	ResultStatus finalResult = ResultStatus::notAvailable;
	ResultStatus requesterResult = ResultStatus::notAvailable;
	std::size_t sinkCalls = 0;
	std::size_t steps = 0;
	std::size_t asks = 0;
	std::size_t parts = 0;
	uint32 silentFromMs = 0;
};


// Runs one upload of the plan through the requester type RequesterT. The requester sends the request with its source; the responder takes it
// and receives into the shared sink. The loop runs until the sink has its Finish and the requester its final, or the step limit. A step is
// 1 ms: both lines deliver what is due, both layers run Process, the responder receives on its held ticket, and the requester sends up to
// four bulk packets (its PARTs), as a link that is free would.
// With silentAfterReceive, the responder goes silent from the step after its Receive: it takes and sends nothing, so the requester's deadline is
// all that ends the upload, and the run ends when the requester has its final.
template<typename RequesterT, typename ResponderT>
RunResult RunUploadModel(const RunPlan& plan, bool reorders, uint32 busyMode, std::size_t maxSteps, uint32 partBytes, bool silentAfterReceive = false) {
	RunResult result{};
	uploadHeld = false;
	uploadFinals = 0;
	uploadFinalResult = ResultStatus::notAvailable;
	heldUpload = UploadTicket{};
	PacketLine reqToResp(plan.session + 1, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	PacketLine respToReq(plan.session + 2, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	ResponderT responder{};
	RequesterT requester{};
	Outbox reqOutbox(&reqToResp, &SendIntoLine, nullptr, nullptr);
	Outbox respOutbox(&respToReq, &SendIntoLine, nullptr, nullptr);
	typename RequesterT::Handle handle(requester, reqOutbox);
	handle.SetSession(static_cast<uint16>(plan.session));
	ModelSink& sink = SharedSink();
	sink.Reset(plan.size, busyMode == 0 ? plan.busyPercent : 0, busyMode == 1, plan.session + 3);
	ModelSource source(plan.size, 0x5A);
	const std::size_t parts = (static_cast<std::size_t>(plan.size) + partBytes - 1) / partBytes;
	result.parts = parts;
	if (busyMode == 3) {
		// Mode 3: the last part's first write is busy. No later part follows it, so only the loss timeout asks for it again.
		sink.busyOnceArmed = true;
		sink.busyOnceOffset = static_cast<uint32>((parts - 1) * partBytes);
	}

	Result<RequestId> sent = handle.template Send<UploadCommand::write, &OnUploadFinal>(UploadRequest{0}, source);
	if (sent.IsErr()) {
		result.finalResult = sent.Error();
		return result;
	}

	bool received = false;
	bool silent = false;
	uint32 silentAtMs = 0;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < maxSteps && (uploadFinals == 0 || (uploadHeld && sink.finishes == 0 && !silent)); step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
		// The responder's ASK of its Receive goes out at the next two Processes, so the silence begins after them.
		if (received && silentAfterReceive && !silent && nowMs >= silentAtMs) {
			silent = true;
			result.silentFromMs = nowMs;
		}

		reqToResp.Deliver(nowMs, [&](std::span<const uint8> packet) {
			if (!silent) {
				(void)responder.Take(Meta{}, packet);
			}
		});
		respToReq.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)requester.Take(Meta{}, packet);
		});
		if (!silent) {
			responder.Process(nowMs * 1000u, respOutbox);
		}

		requester.Process(nowMs * 1000u, reqOutbox);
		if (uploadHeld && !received) {
			received = heldUpload.Receive(sink, UploadStatus::done) == ResultStatus::ok;
			silentAtMs = nowMs + 2;
		}

		for (std::size_t pull = 0; pull < 4; pull++) {
			Meta meta{};
			Result<std::size_t> produced = requester.Next(meta, std::span<uint8>(out));
			if (produced.IsErr()) {
				break;
			}

			(void)reqOutbox.Send(std::span<const uint8>(out.data(), produced.Value()), meta);
		}

		result.steps = step + 1;
	}

	result.ended = sink.finishes == 1;
	result.requesterEnded = uploadFinals == 1;
	result.requesterResult = uploadFinalResult;
	result.reached = uploadHeld;
	result.sinkCalls = sink.calls;
	result.finalResult = sink.finalResult;
	result.asks = respToReq.asks;
	if (sink.finishes == 1 && sink.finalResult == ResultStatus::ok) {
		result.allRight = sink.finalSize == plan.size;
		for (uint32 index = 0; index < plan.size; index++) {
			result.allRight = result.allRight && sink.data[index] == ModelByte(index);
		}

		for (std::size_t part = 0; part < parts; part++) {
			result.allRight = result.allRight && sink.writes[part * partBytes] == 1;
		}
	}

	for (std::size_t index = 0; index < plan.size; index++) {
		if (sink.writes[index] > 1) {
			result.writesOnce = false;
		}
	}

	return result;
}


// The oracle of a seed: the requester ends. When the responder took the request, the sink finishes; a transfer that gets ok holds the
// source's data with each part written once; any other result is an error the sink was given. When the request was lost before the
// responder took it, the sink is untouched and the requester ends with an error.
template<typename RequesterT>
void CheckSeed(uint32 seed, bool reorders) {
	RunPlan plan = PlanOf(seed);
	RunResult result = RunUploadModel<RequesterT, UploadResponder>(plan, reorders, 0, 120000, 50);
	SIM_EXPECT(result.requesterEnded);
	if (result.reached) {
		SIM_EXPECT(result.ended);
	} else {
		// The request was lost before the responder took it: the responder's sink is untouched, and the requester ends with an error.
		SIM_EXPECT(!result.ended);
		SIM_EXPECT(result.sinkCalls == 0);
		SIM_EXPECT(result.requesterResult != ResultStatus::ok);
	}

	SIM_EXPECT(result.writesOnce);
	if (result.finalResult == ResultStatus::ok) {
		SIM_EXPECT(result.allRight);
	}
}


// Two thousand seeds of each requester: the window of 16 and of 32, on a link that keeps order and on one that reorders.
void TestUploadModelInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckSeed<UploadRequester16>(seed, false);
		} else {
			CheckSeed<UploadRequester32>(seed, false);
		}
	}
}


void TestUploadModelReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckSeed<UploadRequester16Reorder>(seed, true);
		} else {
			CheckSeed<UploadRequester32Reorder>(seed, true);
		}
	}
}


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
// timeout within two reply timeouts of the responder's last ask (the requester's deadline is armed by that ask, plus a step to take it).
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


// The mixed layer. Two nodes, A and B, each run one requests layer that both requests and serves. Four transfers run at once, one in each
// direction for each kind: A uploads to B, B downloads from A, B uploads to A, and A downloads from B. Each node has two open requests, two
// tickets and two transfers. The four sinks are the receivers: sinkBUpload, sinkBDownload (B's download), sinkAUpload and sinkADownload.
enum class MixedCommand : uint8 {
	read = 0x43,
	write = 0x44
};


enum class MixedStatus : uint8 {
	done = 0
};


struct MixedRequest {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<MixedRequest> {
	static consteval auto Layout() {
		return Fields<MixedRequest>()
			.Field<&MixedRequest::which>();
	}
};

}


using MixedCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<MixedCommand::read>()
			.Request<MixedRequest>()
			.Reply<MixedStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000)
		.Command<MixedCommand::write>()
			.Request<MixedRequest>()
			.Reply<MixedStatus>()
			.Upload()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using MixedReadTicket = VUB::Ticket<MixedCommands, MixedCommand::read>;
using MixedWriteTicket = VUB::Ticket<MixedCommands, MixedCommand::write>;


// Each node's handlers keep its tickets in its own slot: node 0 is A, node 1 is B.
inline std::array<MixedReadTicket, 2> heldRead{};
inline std::array<MixedWriteTicket, 2> heldWrite{};
inline std::array<bool, 2> readHeld{};
inline std::array<bool, 2> writeHeld{};
inline std::size_t mixedFinals = 0;
inline std::size_t mixedErrorFinals = 0;


template<std::size_t node>
void OnMixedRead(MixedReadTicket ticket, const MixedRequest& body) {
	(void)body;
	heldRead[node] = ticket;
	readHeld[node] = true;
}


template<std::size_t node>
void OnMixedWrite(MixedWriteTicket ticket, const MixedRequest& body) {
	(void)body;
	heldWrite[node] = ticket;
	writeHeld[node] = true;
}


void OnMixedFinal(const VUB::Final<MixedStatus, VUB::NoBody>& reply) {
	(void)reply;
	mixedFinals++;
	if (reply.result != ResultStatus::ok) {
		mixedErrorFinals++;
	}
}


template<std::size_t node>
using MixedNodeHandlers = VUB::Handlers<
	VUB::On<MixedCommand::read, &OnMixedRead<node>>,
	VUB::On<MixedCommand::write, &OnMixedWrite<node>>>;


template<std::size_t node, bool reorders>
using MixedNode = VUB::RequestsOf<MixedCommands, MixedNodeHandlers<node>, RequestsOptions{.open = 2, .tickets = 2, .transfers = 2, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .reorders = reorders}>;


// The four sinks of the mixed run, and the number of the sink a run reads. The sinks are static: each is a megabyte.
inline std::array<ModelSink, 4> mixedSinks{};


// The mixed run of the plan on the two nodes. Each step is 1 ms, as in the other models. A node serves a read and receives a write on its
// held tickets, and sends its bulk packets for both kinds of transfer.
template<bool reorders>
bool RunMixedModel(const RunPlan& plan, std::size_t maxSteps) {
	readHeld = {false, false};
	writeHeld = {false, false};
	heldRead = {};
	heldWrite = {};
	mixedFinals = 0;
	mixedErrorFinals = 0;
	PacketLine aToB(plan.session + 1, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	PacketLine bToA(plan.session + 2, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	MixedNode<0, reorders> nodeA{};
	MixedNode<1, reorders> nodeB{};
	Outbox outboxA(&aToB, &SendIntoLine, nullptr, nullptr);
	Outbox outboxB(&bToA, &SendIntoLine, nullptr, nullptr);
	typename MixedNode<0, reorders>::Handle handleA(nodeA, outboxA);
	typename MixedNode<1, reorders>::Handle handleB(nodeB, outboxB);
	handleA.SetSession(static_cast<uint16>(plan.session));
	handleB.SetSession(static_cast<uint16>(plan.session + 1));
	for (std::size_t index = 0; index < 4; index++) {
		mixedSinks[index].Reset(plan.size, plan.busyPercent, false, plan.session + 3 + static_cast<uint32>(index));
	}

	ModelSource uploadFromA(plan.size, 0x5A);
	ModelSource uploadFromB(plan.size, 0x6B);
	ModelSource downloadFromA(plan.size, 0x7C);
	ModelSource downloadFromB(plan.size, 0x8D);
	// The send of each of the four transfers: A's upload and download, and B's upload and download.
	Result<RequestId> sentAUpload = handleA.template Send<MixedCommand::write, &OnMixedFinal>(MixedRequest{0}, uploadFromA);
	Result<RequestId> sentADownload = handleA.template Send<MixedCommand::read, &OnMixedFinal>(MixedRequest{0}, mixedSinks[3]);
	Result<RequestId> sentBUpload = handleB.template Send<MixedCommand::write, &OnMixedFinal>(MixedRequest{0}, uploadFromB);
	Result<RequestId> sentBDownload = handleB.template Send<MixedCommand::read, &OnMixedFinal>(MixedRequest{0}, mixedSinks[1]);
	if (sentAUpload.IsErr() || sentADownload.IsErr() || sentBUpload.IsErr() || sentBDownload.IsErr()) {
		return false;
	}

	bool servedA = false;
	bool servedB = false;
	bool receivedA = false;
	bool receivedB = false;
	std::array<uint8, 64> out{};
	// A run goes on while a request is open on a node, and while a sink that has its request is not finished. A request lost before the
	// responder takes it never reaches its sink, so the loop does not wait for that sink.
	for (std::size_t step = 0; step < maxSteps && (mixedFinals < 4 || mixedSinks[1].finishes == 0 || mixedSinks[3].finishes == 0 || (writeHeld[1] && mixedSinks[0].finishes == 0) || (writeHeld[0] && mixedSinks[2].finishes == 0)); step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
		aToB.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)nodeB.Take(Meta{}, packet);
		});
		bToA.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)nodeA.Take(Meta{}, packet);
		});
		nodeA.Process(nowMs * 1000u, outboxA);
		nodeB.Process(nowMs * 1000u, outboxB);
		if (readHeld[0] && !servedA) {
			servedA = heldRead[0].Send(downloadFromA, MixedStatus::done) == ResultStatus::ok;
		}

		if (readHeld[1] && !servedB) {
			servedB = heldRead[1].Send(downloadFromB, MixedStatus::done) == ResultStatus::ok;
		}

		if (writeHeld[0] && !receivedA) {
			receivedA = heldWrite[0].Receive(mixedSinks[2], MixedStatus::done) == ResultStatus::ok;
		}

		if (writeHeld[1] && !receivedB) {
			receivedB = heldWrite[1].Receive(mixedSinks[0], MixedStatus::done) == ResultStatus::ok;
		}

		for (std::size_t pull = 0; pull < 4; pull++) {
			Meta meta{};
			Result<std::size_t> producedA = nodeA.Next(meta, std::span<uint8>(out));
			if (producedA.IsOk()) {
				(void)outboxA.Send(std::span<const uint8>(out.data(), producedA.Value()), meta);
			}

			Meta metaB{};
			Result<std::size_t> producedB = nodeB.Next(metaB, std::span<uint8>(out));
			if (producedB.IsOk()) {
				(void)outboxB.Send(std::span<const uint8>(out.data(), producedB.Value()), metaB);
			}
		}
	}

	return true;
}


// The oracle of a mixed seed: the four requests end on their requesters. The two download sinks finish with their requests; a responder sink
// finishes when its request arrived, and an ok transfer holds the data of its source with each part written once.
template<bool reorders>
void CheckMixedSeed(uint32 seed) {
	RunPlan plan = PlanOf(seed);
	bool started = RunMixedModel<reorders>(plan, 120000);
	SIM_EXPECT(started);
	SIM_EXPECT(mixedFinals == 4);
	// The responder sinks are the two upload receivers: sink 0 is B's, sink 2 is A's. A request lost before its responder takes it leaves
	// its sink untouched, and the requester of that request ends with an error.
	std::size_t unreached = 0;
	if (!writeHeld[1]) {
		unreached++;
	}

	if (!writeHeld[0]) {
		unreached++;
	}

	SIM_EXPECT(unreached <= mixedErrorFinals);
	for (std::size_t index = 0; index < 4; index++) {
		const ModelSink& sink = mixedSinks[index];
		const bool responderSink = index == 0 || index == 2;
		const bool reached = index == 0 ? writeHeld[1] : writeHeld[0];
		if (responderSink && !reached) {
			SIM_EXPECT(sink.finishes == 0);
			SIM_EXPECT(sink.calls == 0);
		} else {
			SIM_EXPECT(sink.finishes == 1);
		}

		bool writesOnce = true;
		for (std::size_t part = 0; part < plan.size; part++) {
			writesOnce = writesOnce && sink.writes[part] <= 1;
		}

		SIM_EXPECT(writesOnce);
		if (sink.finishes == 1 && sink.finalResult == ResultStatus::ok) {
			SIM_EXPECT(sink.finalSize == plan.size);
			for (uint32 offset = 0; offset < plan.size; offset++) {
				SIM_EXPECT(sink.data[offset] == ModelByte(offset));
			}
		}
	}
}


void TestMixedInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		CheckMixedSeed<false>(seed);
	}
}


void TestMixedReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		CheckMixedSeed<true>(seed);
	}
}


int main() {
	TestUploadModelInOrderLinks();
	TestUploadModelReorderingLinks();
	TestOneMebibyteUploadArrives();
	TestBusySinkUploadEndsOk();
	TestSilentResponderEndsUpload();
	TestLastPartBusyAsksAfterReplyTimeout();
	TestMixedInOrderLinks();
	TestMixedReorderingLinks();
	return SimFinish("TestVubUploadModel");
}
