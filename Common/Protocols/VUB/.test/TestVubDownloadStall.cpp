#include "SimCheck.h"
#include <Protocols/VUB/Outbox.h>
#include <Protocols/VUB/Requests.h>
#include <Protocols/VUB/Requests/Transfer.h>
#include <Protocols/VUB/Requests/Wire.h>
#include <Utilities/DataTypes.h>
#include <Utilities/Result/Result.h>
#include <Utilities/Result/ResultStatus.h>
#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <limits>
#include <span>

using namespace VUB;

// StallAsks: a receiver ends its download with timeout after k asks in a row with no new part. The test plays the sender through the wire's
// encoders, and reads the packets the layer sends. Times are in microseconds: the reply timeout of the command is one second.


enum class StallCommand : uint8 {
	read = 0x32
};


enum class StallStatus : uint8 {
	done = 0
};


struct StallRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<StallRead> {
	static consteval auto Layout() {
		return Fields<StallRead>()
			.Field<&StallRead::which>();
	}
};

}


using StallCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<StallCommand::read>()
			.Request<StallRead>()
			.Reply<StallStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


inline std::size_t stallFinalCalls = 0;
inline ResultStatus stallFinalResult = ResultStatus::notAvailable;


void OnStallFinal(const VUB::Final<StallStatus, VUB::NoBody>& reply) {
	stallFinalCalls++;
	stallFinalResult = reply.result;
}


// The packets the layer sent: up to 256 of them, each kept up to 64 bytes.
struct StallLog {
	std::array<std::array<uint8, 64>, 256> packets{};
	std::array<std::size_t, 256> lengths{};
	std::size_t count = 0;
	// Called after an ASK is recorded, so a test can settle the request or open another one during the send.
	std::function<void()> onAsk;
};


ResultStatus RecordStall(void* owner, std::span<const uint8> packet, const Meta&) {
	StallLog* log = static_cast<StallLog*>(owner);
	if (log->count < log->packets.size()) {
		std::size_t length = std::min<std::size_t>(packet.size(), 64);
		for (std::size_t index = 0; index < length; index++) {
			log->packets[log->count][index] = packet[index];
		}

		log->lengths[log->count] = packet.size();
	}

	log->count++;
	if (!packet.empty() && packet[0] == RequestWire::KindAsk && log->onAsk) {
		std::function<void()> callback = log->onAsk;
		log->onAsk = nullptr;
		callback();
	}

	return ResultStatus::ok;
}


// The number of ASK packets the log holds.
std::size_t CountAsks(const StallLog& log) {
	std::size_t asks = 0;
	for (std::size_t index = 0; index < log.count && index < log.packets.size(); index++) {
		if (log.packets[index][0] == RequestWire::KindAsk) {
			asks++;
		}
	}

	return asks;
}


// True when the last packet the log holds is an ASK with the done flag.
bool LastAskDone(const StallLog& log) {
	if (log.count == 0 || log.count > log.packets.size()) {
		return false;
	}

	const std::size_t last = log.count - 1;
	return log.packets[last][0] == RequestWire::KindAsk && (log.packets[last][4] & RequestWire::AskDoneFlag) != 0;
}


// The byte of the sender's data at an offset.
uint8 StallByte(uint32 offset) {
	return static_cast<uint8>((offset * 97u + (offset >> 6)) & 0xFFu);
}


// A sink that keeps the data at its offsets and counts the writes of each offset, and the Finish of the transfer.
class StallSink : public VUB::ISink {
public:
	std::array<uint8, 1024> data{};
	std::array<uint8, 1024> writesAt{};
	std::size_t finishes = 0;
	ResultStatus finalResult = ResultStatus::notAvailable;


	bool busyAll = false;


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		if (busyAll) {
			return ResultStatus::busy;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		writesAt[offset]++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)size;
		(void)crc;
		finishes++;
		finalResult = result;
	}
};


// The receiver of the tests: one requester with two open requests and one transfer, a window of 16 parts of 50 bytes. The receivers of the
// tests differ in stallAsks only.
using StallReceiver = VUB::RequestsOf<StallCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .stallAsks = 3}>;

// The same receiver with one ask to a stall: its first ask is the k-th, so the race below sends one ask that ends its request.
using StallOneReceiver = VUB::RequestsOf<StallCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .stallAsks = 1}>;


struct StallSession {
	uint8 number0 = 0;
	uint8 number1 = 0;
	uint8 tag = 0;
};


StallSession StallIdentity(const StallLog& log) {
	StallSession session{};
	if (log.count == 0) {
		return session;
	}

	const std::size_t last = log.count - 1;
	session.number0 = log.packets[last][2];
	session.number1 = log.packets[last][3];
	session.tag = log.packets[last][4];
	return session;
}


template<typename HandleT>
Result<RequestId> SendStall(HandleT& handle, ISink& sink) {
	return handle.template Send<StallCommand::read, &OnStallFinal>(StallRead{0}, sink);
}


template<typename LayerT>
bool TakeStallStart(LayerT& layer, const StallSession& session, uint32 size, uint8 width, uint32 dataTag) {
	RequestWire::StartFields start{};
	start.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	start.tag = session.tag;
	start.size = size;
	start.partBytes = 50;
	start.width = width;
	start.dataTag = dataTag;
	std::array<uint8, RequestWire::StartSize> packet{};
	const std::size_t length = RequestWire::EncodeStart(start, std::span<uint8>(packet));
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


template<typename LayerT>
bool TakeStallPart(LayerT& layer, const StallSession& session, uint32 index, uint32 size) {
	const uint32 offset = index * 50u;
	const uint32 bytes = std::min<uint32>(50u, size - offset);
	std::array<uint8, 64> data{};
	for (uint32 byte = 0; byte < bytes; byte++) {
		data[byte] = StallByte(offset + byte);
	}

	RequestWire::PartFields part{};
	part.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	part.tag = session.tag;
	part.index = index;
	std::array<uint8, 64> packet{};
	const std::size_t length = RequestWire::EncodePart(part, std::span<const uint8>(data.data(), bytes), 3, std::span<uint8>(packet));
	return length > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


template<typename LayerT>
bool TakeStallFinal(LayerT& layer, const StallSession& session, uint8 code, uint8 status) {
	std::array<uint8, RequestWire::FinalHeader> packet{};
	packet[0] = RequestWire::KindFinal;
	packet[1] = session.number0;
	packet[2] = session.number1;
	packet[3] = session.tag;
	packet[4] = code;
	packet[5] = status;
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), packet.size())).IsOk();
}


// A sender that stops after its START: the asks go out at each reply timeout, and the k-th ask in a row with no part ends the transfer with
// timeout. Each ask after the first is the reply timeout's re-ask, so the transfer ends at the third ask, and no ask goes out after it.
void TestSilentSenderEndsAfterKAsks() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(21);
	StallSink sink{};
	stallFinalCalls = 0;
	SIM_EXPECT(SendStall(handle, sink).IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));

	uint32 now = 1000;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 1);

	now += 1000000u;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 2);
	SIM_EXPECT(sink.finishes == 0 && stallFinalCalls == 0);

	now += 1000000u;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 3);
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::timeout);
	SIM_EXPECT(stallFinalCalls == 1 && stallFinalResult == ResultStatus::timeout);

	now += 1000000u;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 3);
	SIM_EXPECT(sink.finishes == 1 && stallFinalCalls == 1);
}


// A sender that answers only every (k-1)th ask: with k of 3, every second ask brings the next part. Two asks in a row with no part never make
// three, so the transfer does not stall; it gets every part, and its FINAL ends it with ok. The counter resets at each new part.
void TestAnswersEveryKMinusOneAskFinishes() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(22);
	StallSink sink{};
	stallFinalCalls = 0;
	SIM_EXPECT(SendStall(handle, sink).IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));

	const uint32 parts = 20;
	uint32 next = 0;
	std::size_t seen = 0;
	uint32 now = 1000;
	layer.Process(now, outbox);
	for (std::size_t round = 0; round < 400 && !LastAskDone(log); round++) {
		now += 1000000u;
		layer.Process(now, outbox);
		const std::size_t asks = CountAsks(log);
		while (seen < asks) {
			seen++;
			if (seen % 2 == 0 && next < parts) {
				SIM_EXPECT(TakeStallPart(layer, session, next, 1000));
				next++;
			}
		}
	}

	SIM_EXPECT(next == parts);
	SIM_EXPECT(LastAskDone(log));
	SIM_EXPECT(sink.finishes == 0);
	SIM_EXPECT(stallFinalCalls == 0);
	for (uint32 index = 0; index < parts; index++) {
		SIM_EXPECT(sink.writesAt[index * 50] == 1);
	}

	SIM_EXPECT(TakeStallFinal(layer, session, RequestWire::CodeOk, static_cast<uint8>(StallStatus::done)));
	SIM_EXPECT(stallFinalCalls == 1 && stallFinalResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::ok);
}


// The FINAL is lost after the done ask: every part is held and the done ask is sent, so the reply deadline guards the FINAL. The request ends
// with timeout at the deadline, not before it.
void TestLostFinalAfterDoneEndsAtTheDeadline() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(23);
	StallSink sink{};
	stallFinalCalls = 0;
	SIM_EXPECT(SendStall(handle, sink).IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));

	uint32 now = 1000;
	layer.Process(now, outbox);
	for (uint32 index = 0; index < 20; index++) {
		SIM_EXPECT(TakeStallPart(layer, session, index, 1000));
	}

	now = 2000;
	layer.Process(now, outbox);
	SIM_EXPECT(LastAskDone(log));
	SIM_EXPECT(stallFinalCalls == 0);

	now = 2000 + 999999u;
	layer.Process(now, outbox);
	SIM_EXPECT(stallFinalCalls == 0 && sink.finishes == 0);

	now = 2000 + 1000000u;
	layer.Process(now, outbox);
	SIM_EXPECT(stallFinalCalls == 1 && stallFinalResult == ResultStatus::timeout);
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::timeout);
}


// A sender that sends only parts the sink refuses as busy: each refused part was asked, so the sender is alive and the counter is reset by
// each. More than k asks go out, and the transfer does not end with timeout; the application cancels it.
void TestBusyPartsAreProgressForStallAsks() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(24);
	StallSink sink{};
	sink.busyAll = true;
	stallFinalCalls = 0;
	SIM_EXPECT(SendStall(handle, sink).IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));

	uint32 now = 1000;
	layer.Process(now, outbox);
	// A refused part pauses the next Process, so the sender sends one in every other round: each ask is followed by a refused part, and the
	// asks of the rounds in between are paused.
	for (std::size_t round = 0; round < 10; round++) {
		now += 1000000u;
		layer.Process(now, outbox);
		if (round % 2 == 0) {
			SIM_EXPECT(TakeStallPart(layer, session, 0, 1000));
		}
	}

	SIM_EXPECT(CountAsks(log) > 3);
	SIM_EXPECT(sink.finishes == 0 && stallFinalCalls == 0);
	SIM_EXPECT(sink.writesAt[0] == 0);
}


// During the send of the ASK that ends a download (k = 1), the request closes and a new one opens in the freed slot. The new request is not
// settled by the count of the ask that was sent for the old one: its final is not called, and its sink is not finished.
void TestRequestClosedDuringAskSendIsNotSettledByTheOldCount() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallOneReceiver layer{};
	StallOneReceiver::Handle handle(layer, outbox);
	handle.SetSession(25);
	StallSink sinkOld{};
	StallSink sinkNew{};
	stallFinalCalls = 0;
	SIM_EXPECT(SendStall(handle, sinkOld).IsOk());
	StallSession oldSession = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, oldSession, 1000, 3, 0x5A));

	bool replaced = false;
	log.onAsk = [&]() {
		replaced = TakeStallFinal(layer, oldSession, RequestWire::CodeOk, static_cast<uint8>(StallStatus::done));
		Result<RequestId> next = handle.template Send<StallCommand::read, &OnStallFinal>(StallRead{0}, sinkNew);
		replaced = replaced && next.IsOk();
	};

	layer.Process(1000, outbox);
	SIM_EXPECT(replaced);
	SIM_EXPECT(stallFinalCalls == 1 && stallFinalResult == ResultStatus::ok);
	SIM_EXPECT(sinkNew.finishes == 0);
}


// The index of the last packet of the log, which is the newest one. The log holds the packet's bytes up to 64, and its length.
std::size_t LastPacket(const StallLog& log) {
	return log.count - 1;
}


// Decodes the ASK at index of the log, with a part number of 3 bytes wide. Returns false when it is not an ASK that decodes.
bool DecodeLoggedAsk(const StallLog& log, std::size_t index, RequestWire::AskFields& ask, std::array<RequestWire::PartRange, 4>& ranges) {
	return RequestWire::DecodeAsk(std::span<const uint8>(log.packets[index].data(), log.lengths[index]), 3, ask, ranges);
}


// A download paused by its requester: no ASK goes out while it is paused, so the ten reply timeouts that pass make no ask and count no stall.
// The first ASK asks the window, and a resume brings it again with the resume flag, so the window's parts are asked once more.
void TestPausedDownloadSendsNoAskAndIgnoresStall() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(31);
	StallSink sink{};
	stallFinalCalls = 0;
	Result<RequestId> sent = SendStall(handle, sink);
	SIM_EXPECT(sent.IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));

	uint32 now = 1000;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 1);
	SIM_EXPECT(handle.Pause(sent.Value()) == ResultStatus::ok);
	for (uint32 step = 0; step < 10; step++) {
		now += 1000000u;
		layer.Process(now, outbox);
	}

	SIM_EXPECT(CountAsks(log) == 1);
	SIM_EXPECT(sink.finishes == 0);
	SIM_EXPECT(stallFinalCalls == 0);
}


// The first ASK after a resume carries the resume flag, and it asks every part of the window that is not held, as one range. The first ASK
// before the pause carries no flag, and the ASKs after the resume's one carry none either.
void TestResumeAskCarriesTheFlagAndAsksTheWindow() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(32);
	StallSink sink{};
	Result<RequestId> sent = SendStall(handle, sink);
	SIM_EXPECT(sent.IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));

	uint32 now = 1000;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 1);
	SIM_EXPECT((log.packets[0][4] & RequestWire::AskResumeFlag) == 0);

	SIM_EXPECT(handle.Pause(sent.Value()) == ResultStatus::ok);
	now += 1000000u;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 1);

	SIM_EXPECT(handle.Resume(sent.Value()) == ResultStatus::ok);
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 2);
	const std::size_t resumed = LastPacket(log);
	SIM_EXPECT(log.packets[resumed][0] == RequestWire::KindAsk);
	SIM_EXPECT((log.packets[resumed][4] & RequestWire::AskResumeFlag) != 0);
	SIM_EXPECT((log.packets[resumed][4] & RequestWire::AskDoneFlag) == 0);

	RequestWire::AskFields ask{};
	std::array<RequestWire::PartRange, 4> ranges{};
	SIM_EXPECT(DecodeLoggedAsk(log, resumed, ask, ranges));
	SIM_EXPECT(ask.count == 1);
	SIM_EXPECT(ranges[0].first == 0);
	SIM_EXPECT(ranges[0].length == 16);

	now += 1000000u;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 3);
	SIM_EXPECT((log.packets[LastPacket(log)][4] & RequestWire::AskResumeFlag) == 0);
}


// A download paused for three reply timeouts, then resumed, arrives whole: the sender answers the resume's ASK with the parts, the receiver
// asks done once every part is held, and the FINAL ends the transfer with ok and the right bytes.
void TestPausedDownloadCompletesAfterResume() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(33);
	StallSink sink{};
	stallFinalCalls = 0;
	Result<RequestId> sent = SendStall(handle, sink);
	SIM_EXPECT(sent.IsOk());
	StallSession session = StallIdentity(log);
	const uint32 size = 400;
	const uint32 parts = 8;
	SIM_EXPECT(TakeStallStart(layer, session, size, 3, 0x5A));

	uint32 now = 1000;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 1);
	SIM_EXPECT(handle.Pause(sent.Value()) == ResultStatus::ok);
	for (uint32 step = 0; step < 3; step++) {
		now += 1000000u;
		layer.Process(now, outbox);
	}

	SIM_EXPECT(handle.Resume(sent.Value()) == ResultStatus::ok);
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 2);
	SIM_EXPECT((log.packets[LastPacket(log)][4] & RequestWire::AskResumeFlag) != 0);

	for (uint32 index = 0; index < parts; index++) {
		SIM_EXPECT(TakeStallPart(layer, session, index, size));
	}

	layer.Process(now, outbox);
	SIM_EXPECT(LastAskDone(log));
	SIM_EXPECT(sink.finishes == 0);
	SIM_EXPECT(TakeStallFinal(layer, session, RequestWire::CodeOk, static_cast<uint8>(StallStatus::done)));
	SIM_EXPECT(stallFinalCalls == 1 && stallFinalResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::ok);
	for (uint32 offset = 0; offset < size; offset++) {
		SIM_EXPECT(sink.data[offset] == StallByte(offset));
	}

	for (uint32 index = 0; index < parts; index++) {
		SIM_EXPECT(sink.writesAt[index * 50] == 1);
	}
}


// A pause that outlasts the sender's idle limit, and a sender that then stays silent: the resume's ASKs get no part, so the third stalled ask
// ends the transfer with timeout, through StallAsks. The stall count is not reset by the pause.
void TestResumedSilentSenderEndsWithStallAsks() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(34);
	StallSink sink{};
	stallFinalCalls = 0;
	Result<RequestId> sent = SendStall(handle, sink);
	SIM_EXPECT(sent.IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));

	uint32 now = 1000;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 1);
	SIM_EXPECT(handle.Pause(sent.Value()) == ResultStatus::ok);
	for (uint32 step = 0; step < 3; step++) {
		now += 1000000u;
		layer.Process(now, outbox);
	}

	SIM_EXPECT(CountAsks(log) == 1);
	SIM_EXPECT(sink.finishes == 0);
	SIM_EXPECT(handle.Resume(sent.Value()) == ResultStatus::ok);
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 2);
	SIM_EXPECT(sink.finishes == 0);

	now += 1000000u;
	layer.Process(now, outbox);
	SIM_EXPECT(CountAsks(log) == 3);
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::timeout);
	SIM_EXPECT(stallFinalCalls == 1 && stallFinalResult == ResultStatus::timeout);
}


// The notFound of a pause and a resume: an unknown id, a request that sends and does not receive, and a transfer that has closed. A pause of
// a paused transfer is ok and changes nothing, and so is a resume of a running one.
void TestPauseAndResumeNotFoundCases() {
	StallLog log{};
	Outbox outbox(&log, &RecordStall, nullptr, nullptr);
	StallReceiver layer{};
	StallReceiver::Handle handle(layer, outbox);
	handle.SetSession(35);
	SIM_EXPECT(handle.Pause(RequestId{0x1234}) == ResultStatus::notFound);
	SIM_EXPECT(handle.Resume(RequestId{0x1234}) == ResultStatus::notFound);

	stallFinalCalls = 0;
	Result<RequestId> plain = handle.template Send<StallCommand::read, &OnStallFinal>(StallRead{0});
	SIM_EXPECT(plain.IsOk());
	SIM_EXPECT(handle.Pause(plain.Value()) == ResultStatus::notFound);
	SIM_EXPECT(handle.Resume(plain.Value()) == ResultStatus::notFound);

	StallSink sink{};
	Result<RequestId> sent = SendStall(handle, sink);
	SIM_EXPECT(sent.IsOk());
	StallSession session = StallIdentity(log);
	SIM_EXPECT(TakeStallStart(layer, session, 1000, 3, 0x5A));
	layer.Process(1000, outbox);
	SIM_EXPECT(handle.Pause(sent.Value()) == ResultStatus::ok);
	SIM_EXPECT(handle.Pause(sent.Value()) == ResultStatus::ok);
	SIM_EXPECT(handle.Resume(sent.Value()) == ResultStatus::ok);
	SIM_EXPECT(handle.Resume(sent.Value()) == ResultStatus::ok);

	SIM_EXPECT(TakeStallFinal(layer, session, RequestWire::CodeTimeout, 0));
	SIM_EXPECT(sink.finishes == 1);
	SIM_EXPECT(handle.Pause(sent.Value()) == ResultStatus::notFound);
	SIM_EXPECT(handle.Resume(sent.Value()) == ResultStatus::notFound);
}


int main() {
	TestRequestClosedDuringAskSendIsNotSettledByTheOldCount();
	TestSilentSenderEndsAfterKAsks();
	TestAnswersEveryKMinusOneAskFinishes();
	TestLostFinalAfterDoneEndsAtTheDeadline();
	TestBusyPartsAreProgressForStallAsks();
	TestPausedDownloadSendsNoAskAndIgnoresStall();
	TestResumeAskCarriesTheFlagAndAsksTheWindow();
	TestPausedDownloadCompletesAfterResume();
	TestResumedSilentSenderEndsWithStallAsks();
	TestPauseAndResumeNotFoundCases();
	return SimFinish("TestVubDownloadStall");
}
