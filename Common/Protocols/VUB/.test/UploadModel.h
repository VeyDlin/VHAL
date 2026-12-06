#pragma once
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


// The upload model that the upload test files share: the command, the requesters and the responders, and the run of one upload over the
// packet line. Each test file includes it once, and runs one chain of seeds or one single run.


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


inline void OnUploadWrite(UploadTicket ticket, const UploadRequest& body) {
	(void)body;
	heldUpload = ticket;
	uploadHeld = true;
}


inline void OnUploadFinal(const VUB::Final<UploadStatus, VUB::NoBody>& reply) {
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
	// The pause of the responder's ticket: it starts at the first step from pauseAtMs on, once the ticket has its transfer, and lasts pauseMs.
	// A plan with pauseMs of 0 has no pause.
	uint32 pauseAtMs = 0;
	uint32 pauseMs = 0;
};


inline RunPlan PlanOf(uint32 seed) {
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


// The plan of a seed with a pause: the knobs of PlanOf, and a pause that starts within the first 1.5 s and lasts up to 3 s.
inline RunPlan PausePlanOf(uint32 seed) {
	RunPlan plan = PlanOf(seed);
	VUB::Random random(seed * 40503u + 7u);
	plan.pauseAtMs = 1 + random.Below(1500);
	plan.pauseMs = 1 + random.Below(3000);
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
// four bulk packets (its PARTs), as a link that is free would. The busy mode of the sink: 0 is the plan's chance, 1 is nine busy writes in ten,
// 2 is never busy, and 3 is a sink whose last part is busy once.
// With silentAfterReceive, the responder goes silent two steps after its Receive, once its ASK has gone out: it takes and sends nothing, so
// the requester's deadline is all that ends the upload, and the run ends when the requester has its final.
template<typename RequesterT, typename ResponderT>
inline RunResult RunUploadModel(const RunPlan& plan, bool reorders, uint32 busyMode, std::size_t maxSteps, uint32 partBytes, bool silentAfterReceive = false) {
	RunResult result{};
	uploadHeld = false;
	uploadFinals = 0;
	uploadFinalResult = ResultStatus::notAvailable;
	heldUpload = UploadTicket{};
	ModelLine reqToResp(plan.session + 1, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	ModelLine respToReq(plan.session + 2, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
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
	// The pause of the ticket: paused once the ticket has its transfer and the pause's time has come, and resumed when its length has passed.
	bool paused = false;
	bool resumed = false;
	uint32 resumeAtMs = 0;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < maxSteps && (uploadFinals == 0 || (uploadHeld && sink.finishes == 0 && !silent)); step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
		if (plan.pauseMs > 0 && received && !paused && nowMs >= plan.pauseAtMs) {
			paused = true;
			resumeAtMs = nowMs + plan.pauseMs;
			(void)heldUpload.Pause();
		}

		if (paused && !resumed && nowMs >= resumeAtMs) {
			resumed = true;
			(void)heldUpload.Resume();
		}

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
inline void CheckPlan(const RunPlan& plan, bool reorders) {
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


template<typename RequesterT>
inline void CheckSeed(uint32 seed, bool reorders) {
	CheckPlan<RequesterT>(PlanOf(seed), reorders);
}


// The oracle of a seed with a pause on the responder's ticket: the same checks as CheckSeed, on the plan with the pause.
template<typename RequesterT>
inline void CheckPausedSeed(uint32 seed, bool reorders) {
	CheckPlan<RequesterT>(PausePlanOf(seed), reorders);
}
