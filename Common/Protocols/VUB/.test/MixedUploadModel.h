#pragma once
#include "SimCheck.h"
#include "TransferModel.h"
#include "UploadModel.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <array>
#include <cstddef>
#include <span>

using namespace VUB;


// The mixed layer of the upload model. Two nodes, A and B, each run one requests layer that both requests and serves. Four transfers run at
// once, one in each direction for each kind: A uploads to B, B downloads from A, B uploads to A, and A downloads from B. Each node has two open
// requests, two tickets and two transfers. The four sinks are the receivers: sink 0 is B's upload, sink 1 is B's download, sink 2 is A's
// upload and sink 3 is A's download.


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
inline void OnMixedRead(MixedReadTicket ticket, const MixedRequest& body) {
	(void)body;
	heldRead[node] = ticket;
	readHeld[node] = true;
}


template<std::size_t node>
inline void OnMixedWrite(MixedWriteTicket ticket, const MixedRequest& body) {
	(void)body;
	heldWrite[node] = ticket;
	writeHeld[node] = true;
}


inline void OnMixedFinal(const VUB::Final<MixedStatus, VUB::NoBody>& reply) {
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


// The four sinks of the mixed run. The sinks are static: each is a megabyte.
inline std::array<ModelSink, 4> mixedSinks{};


// The mixed run of the plan on the two nodes. Each step is 1 ms, as in the other models. A node serves a read and receives a write on its
// held tickets, and sends its bulk packets for both kinds of transfer.
template<bool reorders>
inline bool RunMixedModel(const RunPlan& plan, std::size_t maxSteps) {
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
inline void CheckMixedSeed(uint32 seed) {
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
