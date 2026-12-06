#include "LinkFaults.h"
#include "SimCheck.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Protocols/VUB/TestKit/Random.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <vector>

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


// The byte of the device's data at an offset.
uint8 ModelByte(uint32 offset) {
	return static_cast<uint8>((offset * 167u + (offset >> 5)) & 0xFFu);
}


// The device's data: generated, so a megabyte is no buffer.
class ModelSource : public ISource {
public:
	ModelSource(uint32 sizeBytes, uint32 tagValue) : size(sizeBytes), tag(tagValue) {
	}


	uint32 Size() const override {
		return size;
	}


	uint32 Tag() const override {
		return tag;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		if (offset > size || bytes.size() > static_cast<std::size_t>(size - offset)) {
			return ResultStatus::outOfRange;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = ModelByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}


private:
	uint32 size = 0;
	uint32 tag = 0;
};


// The receiver's sink: it keeps the data, counts the writes at each offset, and can answer busy with a chance in percent, from its own seed.
// Its Finish is called once; more than one call is kept, so the model sees it.
class ModelSink : public ISink {
public:
	std::array<uint8, 1048576> data{};
	std::array<uint8, 1048576> writes{};
	std::size_t calls = 0;
	std::size_t finishes = 0;
	ResultStatus finalResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;
	uint32 busyPercent = 0;
	bool busyNinePerTen = false;
	VUB::Random busyRandom{1};


	// Clears the first size bytes of the data and the writes, and sets the busy rule of the run.
	void Reset(uint32 size, uint32 busyChance, bool ninePerTen, uint32 seed) {
		std::fill(data.begin(), data.begin() + size, uint8{0});
		std::fill(writes.begin(), writes.begin() + size, uint8{0});
		calls = 0;
		finishes = 0;
		finalResult = ResultStatus::notAvailable;
		finalSize = 0;
		busyPercent = busyChance;
		busyNinePerTen = ninePerTen;
		busyRandom = VUB::Random(seed);
	}


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		const std::size_t call = calls;
		calls++;
		const bool busy = busyNinePerTen ? (call % 10 != 9) : busyRandom.Chance(busyPercent);
		if (busy) {
			return ResultStatus::busy;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		writes[offset]++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)crc;
		finishes++;
		finalResult = result;
		finalSize = size;
	}
};


// A packet of the line: its bytes, and the time it is due. A line that keeps order gives the packets due times that never fall.
struct LinePacket {
	std::array<uint8, 64> bytes{};
	std::size_t length = 0;
	uint32 due = 0;
};


// One direction of the packet line. It drops by LinkFaults, duplicates by a chance, and delays each copy by up to maxDelayMs. On a line that
// keeps order, a copy is never due before the one sent before it. The ASK packets it carries are counted, for the pacing bound.
class PacketLine {
public:
	PacketLine(uint32 seed, uint32 dropPercent, uint32 dupPercent, uint32 maxDelayMs, bool reorders) :
		faults(LinkFaultPlan{seed, dropPercent, 0, 0, 0}),
		random(seed ^ 0x5BD1E995u),
		dupPercent(dupPercent),
		maxDelayMs(maxDelayMs),
		reorders(reorders)
	{
	}


	ResultStatus Send(std::span<const uint8> packet) {
		if (packet.size() > 64) {
			return ResultStatus::invalidParameter;
		}

		std::array<uint8, 64> copy{};
		std::copy(packet.begin(), packet.end(), copy.begin());
		if (faults.Item(std::span<uint8>(copy.data(), packet.size())) == LinkFaults::Fate::drop) {
			return ResultStatus::ok;
		}

		if (packet.size() > 0 && packet[0] == RequestWire::KindAsk) {
			asks++;
		}

		const uint32 copies = random.Chance(dupPercent) ? 2 : 1;
		for (uint32 index = 0; index < copies; index++) {
			LinePacket entry{};
			entry.length = packet.size();
			std::copy(packet.begin(), packet.end(), entry.bytes.begin());
			entry.due = now + random.Below(maxDelayMs + 1);
			if (!reorders) {
				entry.due = std::max(entry.due, lastDue);
				lastDue = entry.due;
			}

			queue.push_back(entry);
		}

		return ResultStatus::ok;
	}


	// Hands each packet that is due at now to the sink of the line, earliest first, and removes it from the line.
	template<typename Fn>
	void Deliver(uint32 nowMs, Fn&& deliver) {
		now = nowMs;
		while (true) {
			std::size_t best = queue.size();
			for (std::size_t index = 0; index < queue.size(); index++) {
				if (queue[index].due <= nowMs && (best == queue.size() || queue[index].due < queue[best].due)) {
					best = index;
				}
			}

			if (best == queue.size()) {
				return;
			}

			LinePacket entry = queue[best];
			queue.erase(queue.begin() + static_cast<std::ptrdiff_t>(best));
			deliver(std::span<const uint8>(entry.bytes.data(), entry.length));
		}
	}


	std::size_t asks = 0;


private:
	LinkFaults faults;
	VUB::Random random;
	uint32 dupPercent = 0;
	uint32 maxDelayMs = 0;
	bool reorders = false;
	uint32 now = 0;
	uint32 lastDue = 0;
	std::vector<LinePacket> queue;
};


// The receiver's outbox sends into its line; the device's outbox sends into the other line.
ResultStatus SendIntoLine(void* owner, std::span<const uint8> packet, const Meta&) {
	PacketLine* line = static_cast<PacketLine*>(owner);
	return line->Send(packet);
}


// The one sink of the runs: a megabyte of data is too much for the stack of a run.
ModelSink& SharedSink() {
	static ModelSink sink;
	return sink;
}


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
template<typename ReceiverT>
RunResult RunModel(const RunPlan& plan, bool reorders, uint32 busyMode, std::size_t maxSteps, uint32 partBytes) {
	RunResult result{};
	readHeld = false;
	heldTicket = ModelTicket{};
	PacketLine rxToDev(plan.session + 1, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	PacketLine devToRx(plan.session + 2, plan.dropPercent, plan.dupPercent, plan.maxDelayMs, reorders);
	ModelDevice device{};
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

	bool sentData = false;
	std::array<uint8, 64> out{};
	for (std::size_t step = 0; step < maxSteps && sink.finishes == 0; step++) {
		const uint32 nowMs = static_cast<uint32>(step + 1);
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
template<typename ReceiverT>
void CheckSeed(uint32 seed, bool reorders) {
	RunPlan plan = PlanOf(seed);
	RunResult result = RunModel<ReceiverT>(plan, reorders, 0, 120000, 50);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.writesOnce);
	if (result.finalResult == ResultStatus::ok) {
		SIM_EXPECT(result.allRight);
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
	return SimFinish("TestVubDownloadModel");
}
