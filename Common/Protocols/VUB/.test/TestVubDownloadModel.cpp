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

// The randomised model of a download: a device that serves its data and a receiver that takes it, two requests layers joined by a packet line.
// The line drops packets (LinkFaults), duplicates them, delays them, and on a reordering link lets them overtake each other. The model runs
// each seed to its end and checks the result: the transfer ends, and its sink holds the source's data, or the sink got an error. No part is
// written twice. A run is fixed by its seed, so it repeats exactly.


enum class ModelCommand : uint8 {
	read = 0x41
};


enum class ModelStatus : uint8 {
	done = 0
};


struct ModelRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<ModelRead> {
	static consteval auto Layout() {
		return Fields<ModelRead>()
			.Field<&ModelRead::which>();
	}
};

}


using ModelCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<ModelCommand::read>()
			.Request<ModelRead>()
			.Reply<ModelStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using ModelTicket = VUB::Ticket<ModelCommands, ModelCommand::read>;


// The device's handler keeps the ticket of the read; the model sends the data on it after the Take that ran the handler.
inline ModelTicket heldTicket{};
inline bool readHeld = false;


void OnModelRead(ModelTicket ticket, const ModelRead& body) {
	(void)body;
	heldTicket = ticket;
	readHeld = true;
}


using ModelDeviceHandlers = VUB::Handlers<VUB::On<ModelCommand::read, &OnModelRead>>;


// The receiver's final handler: the model reads the transfer's result from the sink, so the final needs no state.
void OnModelFinal(const VUB::Final<ModelStatus, VUB::NoBody>& reply) {
	(void)reply;
}

using ModelDevice = VUB::RequestsOf<ModelCommands, ModelDeviceHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4}>;

// The receivers of the model: a window of 16 or 32 parts, on a link that keeps order or one that reorders.
using ModelReceiver16 = VUB::RequestsOf<ModelCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16}>;
using ModelReceiver16Reorder = VUB::RequestsOf<ModelCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .reorders = true}>;
using ModelReceiver32 = VUB::RequestsOf<ModelCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 32}>;
using ModelReceiver32Reorder = VUB::RequestsOf<ModelCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 32, .reorders = true}>;

// The device and the receivers with the CRC-32 of the transfer on: the device sends it in its FINAL, and the receivers check it with ReadBack.
using ModelCrcDevice = VUB::RequestsOf<ModelCommands, ModelDeviceHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferCrc = true}>;

using ModelCrcReceiver16 = VUB::RequestsOf<ModelCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .transferCrc = true}>;

using ModelCrcReceiver16Reorder = VUB::RequestsOf<ModelCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .reorders = true, .transferCrc = true}>;


// A run's knobs, from its seed: the size of the data, the faults of the line, and the busy chance of the sink.
struct RunPlan {
	uint32 size = 0;
	uint32 dropPercent = 0;
	uint32 dupPercent = 0;
	uint32 maxDelayMs = 0;
	uint32 busyPercent = 0;
	uint32 session = 0;
	// The pause of the requester: it starts at pauseAtMs and lasts pauseMs. A plan with pauseMs of 0 has no pause.
	uint32 pauseAtMs = 0;
	uint32 pauseMs = 0;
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


// The plan of a seed with a pause: the same knobs as PlanOf, and a pause that starts within the first 1.5 s and lasts up to 3 s. The pause
// may outlast the sender's idle limit, and then the transfer ends with timeout, which the oracle accepts.
RunPlan PausePlanOf(uint32 seed) {
	RunPlan plan = PlanOf(seed);
	VUB::Random random(seed * 40503u + 7u);
	plan.pauseAtMs = 1 + random.Below(1500);
	plan.pauseMs = 1 + random.Below(3000);
	return plan;
}


// The results of one model run, for the summary of the checks.
struct RunResult {
	bool ended = false;
	bool allRight = false;
	bool writesOnce = true;
	ResultStatus finalResult = ResultStatus::notAvailable;
	std::size_t steps = 0;
	std::size_t asks = 0;
	std::size_t parts = 0;
};


// Runs one download of the plan through the receiver type ReceiverT. The device starts from the request; the loop runs until the sink has
// its Finish, or the step limit. A step is 1 ms: both lines deliver what is due, both layers run Process, and the device sends up to four
// bulk packets (its START and PARTs), as a link that is free would.
template<typename ReceiverT, typename DeviceT = ModelDevice>
RunResult RunModel(const RunPlan& plan, bool reorders, uint32 busyMode, std::size_t maxSteps, uint32 partBytes) {
	RunResult result{};
	readHeld = false;
	heldTicket = ModelTicket{};
	ModelLine rxToDev(plan.session + 1, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	ModelLine devToRx(plan.session + 2, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	DeviceT device{};
	ReceiverT receiver{};
	Outbox devOutbox(&devToRx, &SendIntoLine, nullptr, nullptr);
	Outbox rxOutbox(&rxToDev, &SendIntoLine, nullptr, nullptr);
	typename ReceiverT::Handle handle(receiver, rxOutbox);
	handle.SetSession(static_cast<uint16>(plan.session));
	ModelSink& sink = SharedSink();
	sink.Reset(plan.size, busyMode == 0 ? plan.busyPercent : 0, busyMode == 1, plan.session + 3);
	ModelSource source(plan.size, 0x3C);
	const std::size_t parts = (static_cast<std::size_t>(plan.size) + partBytes - 1) / partBytes;
	result.parts = parts;

	Result<RequestId> sent = handle.template Send<ModelCommand::read, &OnModelFinal>(ModelRead{0}, sink);
	if (sent.IsErr()) {
		result.finalResult = sent.Error();
		return result;
	}

	const RequestId requestId = sent.Value();

	bool sentData = false;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < maxSteps && sink.finishes == 0; step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
		if (plan.pauseMs > 0 && nowMs == plan.pauseAtMs) {
			(void)handle.Pause(requestId);
		}

		if (plan.pauseMs > 0 && nowMs == plan.pauseAtMs + plan.pauseMs) {
			(void)handle.Resume(requestId);
		}

		rxToDev.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)device.Take(Meta{}, packet);
		});
		devToRx.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)receiver.Take(Meta{}, packet);
		});
		device.Process(nowMs * 1000u, devOutbox);
		receiver.Process(nowMs * 1000u, rxOutbox);
		if (readHeld && !sentData) {
			sentData = heldTicket.Send(source, ModelStatus::done) == ResultStatus::ok;
		}

		for (std::size_t pull = 0; pull < 4; pull++) {
			Meta meta{};
			Result<std::size_t> produced = device.Next(meta, std::span<uint8>(out));
			if (produced.IsErr()) {
				break;
			}

			(void)devOutbox.Send(std::span<const uint8>(out.data(), produced.Value()), meta);
		}

		result.steps = step + 1;
	}

	result.ended = sink.finishes == 1;
	result.finalResult = sink.finalResult;
	result.asks = rxToDev.asks;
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


// The oracle of a seed: the transfer ends; a transfer that gets ok holds the source's data with each part written once; any other result
// is an error the sink was given.
template<typename ReceiverT, typename DeviceT = ModelDevice>
void CheckSeed(uint32 seed, bool reorders) {
	RunPlan plan = PlanOf(seed);
	RunResult result = RunModel<ReceiverT, DeviceT>(plan, reorders, 0, 120000, 50);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.writesOnce);
	if (result.finalResult == ResultStatus::ok) {
		SIM_EXPECT(result.allRight);
	}
}


// The oracle of a CRC run: the line never changes a byte, so a transfer whose CRC is on never ends with the data-changed or corrupt error that a
// CRC mismatch gives. Any other end is one the line can cause, and the oracle of CheckSeed checks it.
template<typename ReceiverT, typename DeviceT>
void CheckCrcSeed(uint32 seed, bool reorders) {
	RunPlan plan = PlanOf(seed);
	RunResult result = RunModel<ReceiverT, DeviceT>(plan, reorders, 0, 120000, 50);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.writesOnce);
	SIM_EXPECT(result.finalResult != ResultStatus::invalidData);
	if (result.finalResult == ResultStatus::ok) {
		SIM_EXPECT(result.allRight);
	}
}


// Two thousand seeds with the CRC on, on a link that keeps order, and two thousand on one that reorders.
void TestModelCrcInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		CheckCrcSeed<ModelCrcReceiver16, ModelCrcDevice>(seed, false);
	}
}


void TestModelCrcReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		CheckCrcSeed<ModelCrcReceiver16Reorder, ModelCrcDevice>(seed, true);
	}
}


// Two thousand seeds of each receiver: the window of 16 and of 32, on a link that keeps order and on one that reorders.
void TestModelInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckSeed<ModelReceiver16>(seed, false);
		} else {
			CheckSeed<ModelReceiver32>(seed, false);
		}
	}
}


void TestModelReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		if (seed % 2 == 0) {
			CheckSeed<ModelReceiver16Reorder>(seed, true);
		} else {
			CheckSeed<ModelReceiver32Reorder>(seed, true);
		}
	}
}


// Two thousand seeds of each receiver with a pause at a random point, on both kinds of link. The oracle is the same: the transfer ends, and an ok
// transfer holds the source's data with each part written once. A pause that outlasts the sender's idle limit ends the transfer with timeout.
void TestModelPausesInOrderLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		RunPlan plan = PausePlanOf(seed);
		RunResult result{};
		if (seed % 2 == 0) {
			result = RunModel<ModelReceiver16>(plan, false, 0, 120000, 50);
		} else {
			result = RunModel<ModelReceiver32>(plan, false, 0, 120000, 50);
		}

		SIM_EXPECT(result.ended);
		SIM_EXPECT(result.writesOnce);
		if (result.finalResult == ResultStatus::ok) {
			SIM_EXPECT(result.allRight);
		}
	}
}


void TestModelPausesReorderingLinks() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		RunPlan plan = PausePlanOf(seed);
		RunResult result{};
		if (seed % 2 == 0) {
			result = RunModel<ModelReceiver16Reorder>(plan, true, 0, 120000, 50);
		} else {
			result = RunModel<ModelReceiver32Reorder>(plan, true, 0, 120000, 50);
		}

		SIM_EXPECT(result.ended);
		SIM_EXPECT(result.writesOnce);
		if (result.finalResult == ResultStatus::ok) {
			SIM_EXPECT(result.allRight);
		}
	}
}


// The sink is busy nine times in ten: the transfer still ends with the right data, and the asks stay under a derived bound. The line is
// perfect, so every part comes once. Each part's arrival is written or made busy; a busy write sends the part back to the window's candidates.
// Each ask takes at least one candidate, and the candidates made in all are one per part plus one per busy write. With nine busy writes
// for each good one, that is one ask per candidate, at most 10 per part, plus the done ask: asks <= 10 * parts + 1. The window does not
// tighten this bound; it only sets the size of the bitmap.
void TestPacingWithBusySink() {
	RunPlan plan{};
	plan.size = 2000;
	plan.session = 77;
	RunResult result = RunModel<ModelReceiver16>(plan, false, 1, 120000, 50);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.finalResult == ResultStatus::ok);
	SIM_EXPECT(result.allRight);
	SIM_EXPECT(result.writesOnce);
	SIM_EXPECT(result.asks <= 10 * result.parts + 1);
}


// One mebibyte in 50-byte parts over a perfect line, with a window of 256 parts: the 20972 parts all come, each written once, and the done
// ask ends the transfer. The part number is three bytes wide here.
void TestOneMebibyteArrives() {
	RunPlan plan{};
	plan.size = 1048576;
	plan.session = 99;
	RunResult result = RunModel<VUB::RequestsOf<ModelCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 256}>>(plan, false, 2, 200000, 50);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.finalResult == ResultStatus::ok);
	SIM_EXPECT(result.allRight);
	SIM_EXPECT(result.writesOnce);
	SIM_EXPECT(result.parts == 20972);
}


int main() {
	TestModelInOrderLinks();
	TestModelReorderingLinks();
	TestPacingWithBusySink();
	TestOneMebibyteArrives();
	TestModelPausesInOrderLinks();
	TestModelPausesReorderingLinks();
	TestModelCrcInOrderLinks();
	TestModelCrcReorderingLinks();
	return SimFinish("TestVubDownloadModel");
}
