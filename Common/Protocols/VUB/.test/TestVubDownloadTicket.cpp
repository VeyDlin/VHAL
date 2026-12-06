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

// The deadline of a sending download, when its TicketTimeoutMs is below the command's ReplyTimeoutMs. The ticket of the download is armed to the
// larger of TicketTimeoutMs and twice ReplyTimeoutMs, so a live receiver that asks once per loss timeout keeps the transfer open, and a silent
// receiver ends it with timeout within two reply timeouts.


enum class TwinCommand : uint8 {
	read = 0x46
};


enum class TwinStatus : uint8 {
	done = 0
};


struct TwinRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<TwinRead> {
	static consteval auto Layout() {
		return Fields<TwinRead>()
			.Field<&TwinRead::which>();
	}
};

}


using TwinCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<TwinCommand::read>()
			.Request<TwinRead>()
			.Reply<TwinStatus>()
			.Download()
			.TicketTimeoutMs(500)
			.ReplyTimeoutMs(1000);
}>;


using TwinTicket = VUB::Ticket<TwinCommands, TwinCommand::read>;


// The device's handler keeps the ticket of the read; the model sends the data on it after the Take that ran the handler.
inline TwinTicket heldTicket{};
inline bool readHeld = false;


void OnTwinRead(TwinTicket ticket, const TwinRead& body) {
	(void)body;
	heldTicket = ticket;
	readHeld = true;
}


void OnTwinFinal(const VUB::Final<TwinStatus, VUB::NoBody>& reply) {
	(void)reply;
}


using TwinDeviceHandlers = VUB::Handlers<VUB::On<TwinCommand::read, &OnTwinRead>>;

using TwinDevice = VUB::RequestsOf<TwinCommands, TwinDeviceHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4}>;

using TwinReceiver = VUB::RequestsOf<TwinCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16}>;


// The results of one run, for the checks of the test.
struct TwinResult {
	bool ended = false;
	bool allRight = false;
	bool writesOnce = true;
	ResultStatus finalResult = ResultStatus::notAvailable;
	std::size_t steps = 0;
};


// Runs one download of size bytes with the sink busy nine times in ten, or silent: when silent, the receiver takes the device's packets but never
// runs Process, so it sends no ask. The loop runs until the sink has its Finish, or the step limit. A step is 1 ms, as in the download model.
TwinResult RunTwin(uint32 size, uint32 session, bool silent, std::size_t maxSteps, uint32 pauseAtStep = 0, uint32 pauseSteps = 0) {
	TwinResult result{};
	readHeld = false;
	heldTicket = TwinTicket{};
	ModelLine rxToDev(session + 1, 0, 0, 0, false);
	ModelLine devToRx(session + 2, 0, 0, 0, false);
	TwinDevice device{};
	TwinReceiver receiver{};
	Outbox devOutbox(&devToRx, &SendIntoLine, nullptr, nullptr);
	Outbox rxOutbox(&rxToDev, &SendIntoLine, nullptr, nullptr);
	typename TwinReceiver::Handle handle(receiver, rxOutbox);
	handle.SetSession(static_cast<uint16>(session));
	ModelSink& sink = SharedSink();
	sink.Reset(size, 0, true, session + 3);
	ModelSource source(size, 0x3C);
	const std::size_t parts = (static_cast<std::size_t>(size) + 49) / 50;

	Result<RequestId> sent = handle.template Send<TwinCommand::read, &OnTwinFinal>(TwinRead{0}, sink);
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
		if (pauseAtStep != 0 && step + 1 == pauseAtStep) {
			(void)handle.Pause(sent.Value());
		}

		if (pauseAtStep != 0 && step + 1 == pauseAtStep + pauseSteps) {
			(void)handle.Resume(sent.Value());
		}

		if (!silent) {
			receiver.Process(nowMs * 1000u, rxOutbox);
		}

		if (readHeld && !sentData) {
			sentData = heldTicket.Send(source, TwinStatus::done) == ResultStatus::ok;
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
	if (sink.finishes == 1 && sink.finalResult == ResultStatus::ok) {
		result.allRight = sink.finalSize == size;
		for (uint32 index = 0; index < size; index++) {
			result.allRight = result.allRight && sink.data[index] == ModelByte(index);
		}

		for (std::size_t part = 0; part < parts; part++) {
			result.allRight = result.allRight && sink.writes[part * 50] == 1;
		}
	}

	for (std::size_t index = 0; index < size; index++) {
		if (sink.writes[index] > 1) {
			result.writesOnce = false;
		}
	}

	return result;
}


// The download twin: the sink is busy nine times in ten, and the ticket's TicketTimeoutMs of 500 is below the 1000 ms reply timeout. The
// transfer still ends ok with the right data, for seeds 1 to 200 (seed 177 among them).
void TestTwinBusySinkEndsOk() {
	for (uint32 seed = 1; seed <= 200; seed++) {
		TwinResult result = RunTwin(2000, seed, false, 120000);
		SIM_EXPECT(result.ended);
		SIM_EXPECT(result.finalResult == ResultStatus::ok);
		SIM_EXPECT(result.allRight);
		SIM_EXPECT(result.writesOnce);
	}
}


// A receiver that goes silent from the start: it takes the device's packets and sends no ask. The device's ticket is armed to twice the reply
// timeout. Its timeline in 1 ms steps: the handler runs and the data is sent at step 1, the ticket is armed at step 2 (the first Process after
// the send), its deadline is step 2002, and the final leaves at that step and reaches the receiver at step 2003. So the sink ends by step 2003.
void TestSilentReceiverEndsDownload() {
	TwinResult result = RunTwin(2000, 77, true, 120000);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.finalResult == ResultStatus::timeout);
	SIM_EXPECT(result.steps <= 2 * 1000u + 3);
}


// A pause shorter than the sender's idle limit (two reply timeouts, 2000 ms here): the sender's ticket is re-armed by the ASKs it takes, and the
// resumed receiver asks again within the limit, so the transfer ends ok with the right data.
void TestPauseShorterThanSenderIdleLimitCompletes() {
	TwinResult result = RunTwin(2000, 81, false, 120000, 20, 1500);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.finalResult == ResultStatus::ok);
	SIM_EXPECT(result.allRight);
	SIM_EXPECT(result.writesOnce);
}


// A pause longer than the sender's idle limit: the receiver is paused twenty steps into a 20000-byte transfer and stays paused for 2500 steps.
// No ASK comes in that time, so the sender's ticket expires two reply timeouts after its last ASK and sends the FINAL timeout, which the receiver
// gets and ends with. The step of the end is at least the limit, and within a few steps of it.
void TestPauseLongerThanSenderIdleLimitEndsWithTimeout() {
	TwinResult result = RunTwin(20000, 79, false, 120000, 20, 2500);
	SIM_EXPECT(result.ended);
	SIM_EXPECT(result.finalResult == ResultStatus::timeout);
	SIM_EXPECT(result.steps >= 2000);
	SIM_EXPECT(result.steps <= 2040);
}


int main() {
	TestTwinBusySinkEndsOk();
	TestSilentReceiverEndsDownload();
	TestPauseShorterThanSenderIdleLimitCompletes();
	TestPauseLongerThanSenderIdleLimitEndsWithTimeout();
	return SimFinish("TestVubDownloadTicket");
}
