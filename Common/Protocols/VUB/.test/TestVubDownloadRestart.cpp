#include "RestartableStack.h"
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
#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

using namespace VUB;

// A sender restart in the randomised model of a download. The device serves its data, and the restart replaces it with a fresh one, which has
// lost the request. The receiver then ends its transfer with timeout through StallAsks, because the fresh device consumes its asks with no
// reply. A new request with ResumeAt, from the sink's written prefix (its base rounded down to a part), then completes with the right bytes.
// The parts below the resumed base are not written again.
//
// The line keeps every packet, so the first START and the resumed START always arrive: a lost START ends its transfer with timeout before any
// part, which is not a mid-transfer restart. Duplicates, delays and a busy sink stay on.


enum class RestartCommand : uint8 {
	read = 0x71
};


enum class RestartStatus : uint8 {
	done = 0
};


struct RestartRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<RestartRead> {
	static consteval auto Layout() {
		return Fields<RestartRead>()
			.Field<&RestartRead::which>();
	}
};

}


using RestartCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<RestartCommand::read>()
			.Request<RestartRead>()
			.Reply<RestartStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using RestartTicket = VUB::Ticket<RestartCommands, RestartCommand::read>;


// The device's handler keeps the ticket of the read, and the model sends the data on it after the Take that ran the handler.
inline RestartTicket heldRestartTicket{};
inline bool restartReadHeld = false;


void OnRestartRead(RestartTicket ticket, const RestartRead& body) {
	(void)body;
	heldRestartTicket = ticket;
	restartReadHeld = true;
}


void OnRestartFinal(const VUB::Final<RestartStatus, VUB::NoBody>& reply) {
	(void)reply;
}


using RestartDevice = VUB::RequestsOf<RestartCommands, VUB::Handlers<VUB::On<RestartCommand::read, &OnRestartRead>>, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4}>;

using RestartReceiver = VUB::RequestsOf<RestartCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .stallAsks = 3}>;


// The outcome of one seed: the first transfer ends with timeout, and the resumed one ends with the data.
struct RestartRun {
	bool firstEndedWithTimeout = false;
	bool resumedEnded = false;
	bool resumedOk = false;
	bool resumedRight = false;
	bool belowBaseWrittenOnce = true;
	ResultStatus resumedResult = ResultStatus::notAvailable;
};


// The number of parts the sink has taken, counted at the part offsets.
std::size_t PartsTaken(const ModelSink& sink, uint32 size, uint32 partBytes) {
	std::size_t taken = 0;
	for (uint32 offset = 0; offset < size; offset += partBytes) {
		if (sink.writes[offset] > 0) {
			taken++;
		}
	}

	return taken;
}


// Runs the seed: the first transfer until the sink holds restartAt parts, the restart, the timeout of the first transfer, and the resumed one
// from the written prefix, with a base inside the next part, which rounds down to the part's start.
RestartRun RunRestart(uint32 seed) {
	RestartRun run{};
	VUB::Random random(seed * 2246822519u + 3u);
	const uint32 size = 1000 + random.Below(1000);
	const uint32 dupPercent = random.Below(6);
	const uint32 maxDelayMs = random.Below(4);
	const uint32 busyPercent = random.Below(21);
	const uint32 session = random.Below(1000);
	const uint32 partBytes = 50;
	const uint32 parts = (size + partBytes - 1) / partBytes;
	const std::size_t restartAt = 2 + random.Below(parts / 2 - 1);

	ModelLine rxToDev(session + 1, 0, dupPercent, maxDelayMs, false);
	ModelLine devToRx(session + 2, 0, dupPercent, maxDelayMs, false);
	RestartableOf<RestartDevice> device;
	device.emplace();
	// The ticket a previous seed held belongs to a device that was destroyed when that run returned: it is forgotten before this run.
	heldRestartTicket = RestartTicket{};
	restartReadHeld = false;
	RestartReceiver receiver{};
	Outbox devOutbox(&devToRx, &SendIntoLine, nullptr, nullptr);
	Outbox rxOutbox(&rxToDev, &SendIntoLine, nullptr, nullptr);
	RestartReceiver::Handle handle(receiver, rxOutbox);
	handle.SetSession(static_cast<uint16>(session));
	ModelSink& sink = SharedSink();
	sink.Reset(size, busyPercent, false, session + 3);
	ModelSource source(size, 0x3C);
	bool sentData = false;
	std::array<uint8, 64> out{};

	// One millisecond of both lines, both layers and the device's bulk packets, as in the download model.
	auto step = [&](uint32 nowMs) {
		rxToDev.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)device->Take(Meta{}, packet);
		});
		devToRx.Deliver(nowMs, [&](std::span<const uint8> packet) {
			(void)receiver.Take(Meta{}, packet);
		});
		device->Process(nowMs * 1000u, devOutbox);
		receiver.Process(nowMs * 1000u, rxOutbox);
		if (restartReadHeld && !sentData) {
			sentData = heldRestartTicket.Send(source, RestartStatus::done) == ResultStatus::ok;
		}

		for (std::size_t pull = 0; pull < 4; pull++) {
			Meta meta{};
			Result<std::size_t> produced = device->Next(meta, std::span<uint8>(out));
			if (produced.IsErr()) {
				break;
			}

			(void)devOutbox.Send(std::span<const uint8>(out.data(), produced.Value()), meta);
		}
	};

	Result<RequestId> sent = handle.template Send<RestartCommand::read, &OnRestartFinal>(RestartRead{0}, sink);
	if (sent.IsErr()) {
		return run;
	}

	// The first transfer runs until the sink holds restartAt parts, and it must not finish before that.
	uint32 nowMs = 1;
	for (; nowMs < 120000 && sink.finishes == 0 && PartsTaken(sink, size, partBytes) < restartAt; nowMs++) {
		step(nowMs);
	}

	if (sink.finishes != 0 || PartsTaken(sink, size, partBytes) < restartAt) {
		return run;
	}

	// The restart: the device is a fresh one, which has no request. Its ticket and its readiness are forgotten with the old one.
	device.reset();
	device.emplace();
	heldRestartTicket = RestartTicket{};
	restartReadHeld = false;
	sentData = false;

	// The first transfer ends with timeout through StallAsks: its asks reach the fresh device, which consumes them with no reply.
	const uint32 timeoutLimit = nowMs + 120000u;
	for (; nowMs < timeoutLimit && sink.finishes == 0; nowMs++) {
		step(nowMs);
	}

	run.firstEndedWithTimeout = sink.finishes == 1 && sink.finalResult == ResultStatus::timeout;
	if (!run.firstEndedWithTimeout) {
		return run;
	}

	// The written prefix, in parts: the first part the sink has not taken. The base is inside that part, so it rounds down to the part's start.
	uint32 prefixParts = 0;
	while (prefixParts < parts && sink.writes[prefixParts * partBytes] > 0) {
		prefixParts++;
	}

	const uint32 base = std::min<uint32>(prefixParts * partBytes + random.Below(partBytes), size);
	const uint32 roundedParts = base / partBytes;
	sink.finishes = 0;
	sink.finalResult = ResultStatus::notAvailable;
	const ResumeAt resume{size, 0x3C, base};
	Result<RequestId> resumed = handle.template Send<RestartCommand::read, &OnRestartFinal>(RestartRead{0}, sink, resume);
	if (resumed.IsErr()) {
		return run;
	}

	const uint32 resumedLimit = nowMs + 120000u;
	for (; nowMs < resumedLimit && sink.finishes == 0; nowMs++) {
		step(nowMs);
	}

	run.resumedEnded = sink.finishes == 1;
	run.resumedResult = sink.finalResult;
	run.resumedOk = run.resumedEnded && sink.finalResult == ResultStatus::ok;
	if (run.resumedOk) {
		run.resumedRight = sink.finalSize == size;
		for (uint32 index = 0; index < size; index++) {
			run.resumedRight = run.resumedRight && sink.data[index] == ModelByte(index);
		}
	}

	for (uint32 part = 0; part < roundedParts; part++) {
		run.belowBaseWrittenOnce = run.belowBaseWrittenOnce && sink.writes[part * partBytes] == 1;
	}

	return run;
}


// A restart in each of two thousand seeds: the first transfer ends with timeout; the resumed one ends ok, with the data, and the parts below
// the resumed base are written once, from the first transfer, and not again.
void TestRestartEndsTimeoutThenResumeCompletes() {
	for (uint32 seed = 1; seed <= 2000; seed++) {
		RestartRun run = RunRestart(seed);
		SIM_EXPECT(run.firstEndedWithTimeout);
		SIM_EXPECT(run.resumedEnded);
		SIM_EXPECT(run.resumedOk);
		SIM_EXPECT(run.resumedRight);
		SIM_EXPECT(run.belowBaseWrittenOnce);
	}
}


int main() {
	TestRestartEndsTimeoutThenResumeCompletes();
	return SimFinish("TestVubDownloadRestart");
}
