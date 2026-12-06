#include "SimCheck.h"
#include <Drivers/Memory/RandomAccess/IRandomAccessMemory.h>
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
#include <limits>
#include <span>

using namespace VUB;

// The receiver of a download, driven through the requests layer alone. The test plays the sender: it writes the START, the PARTs and the
// FINAL with the wire's encoders, and it reads the REQUEST, ASK and CANCEL packets that the layer sends. Each test starts from zero.


enum class FetchCommand : uint8 {
	read = 0x31
};


enum class FetchStatus : uint8 {
	done = 0
};


struct FetchRead {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<FetchRead> {
	static consteval auto Layout() {
		return Fields<FetchRead>()
			.Field<&FetchRead::which>();
	}
};

}


using FetchCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<FetchCommand::read>()
			.Request<FetchRead>()
			.Reply<FetchStatus>()
			.Download()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


// The final handler of the request: the calls and the last result it was given.
inline std::size_t finalCalls = 0;
inline ResultStatus finalResult = ResultStatus::notAvailable;


void OnFetchFinal(const VUB::Final<FetchStatus, VUB::NoBody>& reply) {
	finalCalls++;
	finalResult = reply.result;
}


// The packets the layer sent, each kept up to 64 bytes, which holds the largest ASK of these tests.
struct WireLog {
	std::array<std::array<uint8, 64>, 32> packets{};
	std::array<std::size_t, 32> lengths{};
	std::size_t count = 0;
};


ResultStatus RecordWire(void* owner, std::span<const uint8> packet, const Meta&) {
	WireLog* log = static_cast<WireLog*>(owner);
	if (log->count < log->packets.size()) {
		std::size_t length = std::min<std::size_t>(packet.size(), 64);
		for (std::size_t index = 0; index < length; index++) {
			log->packets[log->count][index] = packet[index];
		}

		log->lengths[log->count] = packet.size();
	}

	log->count++;
	return ResultStatus::ok;
}


// True when the last packet the log holds is exactly the expected bytes.
bool LastIs(const WireLog& log, std::span<const uint8> expected) {
	if (log.count == 0 || log.count > log.packets.size()) {
		return false;
	}

	const std::size_t last = log.count - 1;
	if (log.lengths[last] != expected.size()) {
		return false;
	}

	for (std::size_t index = 0; index < expected.size(); index++) {
		if (log.packets[last][index] != expected[index]) {
			return false;
		}
	}

	return true;
}


// The byte of the sender's data at an offset.
uint8 DataByte(uint32 offset) {
	return static_cast<uint8>((offset * 131u + (offset >> 7)) & 0xFFu);
}


// A sink that keeps the data at its offsets. It counts the calls to Write and the writes that stored, and it can answer busy or an error.
// busyNext makes the next writes busy; busyNinePerTen makes nine of every ten calls busy; failAt is the call that answers ioError.
class ScriptSink : public VUB::ISink {
public:
	std::array<uint8, 1024> data{};
	std::array<uint8, 1024> writesAt{};
	std::size_t writeCalls = 0;
	std::size_t busyNext = 0;
	bool busyNinePerTen = false;
	std::size_t failAt = std::numeric_limits<std::size_t>::max();
	std::size_t finishes = 0;
	ResultStatus finalResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		const std::size_t call = writeCalls;
		writeCalls++;
		if (call == failAt) {
			return ResultStatus::ioError;
		}

		if (busyNext > 0) {
			busyNext--;
			return ResultStatus::busy;
		}

		if (busyNinePerTen && call % 10 != 9) {
			return ResultStatus::busy;
		}

		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		writesAt[offset]++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)crc;
		finishes++;
		finalResult = result;
		finalSize = size;
	}
};


// The receiver layers of these tests. Each is one requester with two open requests and one transfer, parts of 50 bytes and four asked
// ranges; they differ in the window, and FetchReorderer declares a link that reorders.
using FetchReceiver = VUB::RequestsOf<FetchCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16}>;

using FetchReorderer = VUB::RequestsOf<FetchCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .reorders = true}>;

using FetchSmallWindow = VUB::RequestsOf<FetchCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 8}>;

using FetchWideWindow = VUB::RequestsOf<FetchCommands, VUB::Handlers<>, RequestsOptions{.open = 2, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 32}>;


// The identity of one download: the number and the tag of its REQUEST, which the sender's packets carry.
struct Session {
	uint8 number0 = 0;
	uint8 number1 = 0;
	uint8 tag = 0;
};


// The identity of the last REQUEST the log holds.
Session RequestIdentity(const WireLog& log) {
	Session session{};
	if (log.count == 0) {
		return session;
	}

	const std::size_t last = log.count - 1;
	session.number0 = log.packets[last][2];
	session.number1 = log.packets[last][3];
	session.tag = log.packets[last][4];
	return session;
}


// Sends a download of the command with the sink, through the handle; the request's result is returned.
template<typename HandleT>
Result<RequestId> SendFetch(HandleT& handle, ISink& sink) {
	return handle.template Send<FetchCommand::read, &OnFetchFinal>(FetchRead{0}, sink);
}


// Sends a START of the data, with the number and tag of the request.
template<typename LayerT>
bool TakeStart(LayerT& layer, const Session& session, uint32 size, uint16 partBytes, uint8 width, uint32 dataTag) {
	RequestWire::StartFields start{};
	start.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	start.tag = session.tag;
	start.size = size;
	start.partBytes = partBytes;
	start.width = width;
	start.dataTag = dataTag;
	std::array<uint8, RequestWire::StartSize> packet{};
	const std::size_t length = RequestWire::EncodeStart(start, std::span<uint8>(packet));
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// Sends a PART of the data at an index, with the bytes of a 50-byte part (the last part may be shorter).
template<typename LayerT>
bool TakePart(LayerT& layer, const Session& session, uint32 index, uint32 size) {
	const uint32 offset = index * 50u;
	const uint32 bytes = std::min<uint32>(50u, size - offset);
	std::array<uint8, 64> data{};
	for (uint32 byte = 0; byte < bytes; byte++) {
		data[byte] = DataByte(offset + byte);
	}

	RequestWire::PartFields part{};
	part.number = static_cast<uint16>(session.number0 | (session.number1 << 8));
	part.tag = session.tag;
	part.index = index;
	std::array<uint8, 64> packet{};
	const std::size_t length = RequestWire::EncodePart(part, std::span<const uint8>(data.data(), bytes), 3, std::span<uint8>(packet));
	return length > 0 && layer.Take(Meta{}, std::span<const uint8>(packet.data(), length)).IsOk();
}


// Sends the FINAL of the request with a code and a status.
template<typename LayerT>
bool TakeFinal(LayerT& layer, const Session& session, uint8 code, uint8 status) {
	std::array<uint8, RequestWire::FinalHeader> packet{};
	packet[0] = RequestWire::KindFinal;
	packet[1] = session.number0;
	packet[2] = session.number1;
	packet[3] = session.tag;
	packet[4] = code;
	packet[5] = status;
	return layer.Take(Meta{}, std::span<const uint8>(packet.data(), packet.size())).IsOk();
}


// The ASK bytes of the given ranges with the given flags: the count, then first (3 bytes) and length (2 bytes) of each range.
template<std::size_t Count>
std::array<uint8, RequestWire::AskHeader + Count * 5> AskBytes(const Session& session, uint8 flags, uint32 dataTag, const std::array<RequestWire::PartRange, Count>& ranges) {
	std::array<uint8, RequestWire::AskHeader + Count * 5> bytes{};
	bytes[0] = RequestWire::KindAsk;
	bytes[1] = session.number0;
	bytes[2] = session.number1;
	bytes[3] = session.tag;
	bytes[4] = flags;
	bytes[5] = static_cast<uint8>(dataTag & 0xFFu);
	bytes[6] = static_cast<uint8>((dataTag >> 8) & 0xFFu);
	bytes[7] = static_cast<uint8>((dataTag >> 16) & 0xFFu);
	bytes[8] = static_cast<uint8>((dataTag >> 24) & 0xFFu);
	bytes[9] = static_cast<uint8>(Count);
	for (std::size_t index = 0; index < Count; index++) {
		const std::size_t at = RequestWire::AskHeader + index * 5;
		bytes[at] = static_cast<uint8>(ranges[index].first & 0xFFu);
		bytes[at + 1] = static_cast<uint8>((ranges[index].first >> 8) & 0xFFu);
		bytes[at + 2] = static_cast<uint8>((ranges[index].first >> 16) & 0xFFu);
		bytes[at + 3] = static_cast<uint8>(ranges[index].length & 0xFFu);
		bytes[at + 4] = static_cast<uint8>(ranges[index].length >> 8);
	}

	return bytes;
}


// The START is answered by the ASK of the first window, in hex: one range of the window's parts.
void TestStartIsAnsweredWithAnAskInHex() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReceiver layer{};
	FetchReceiver::Handle handle(layer, outbox);
	handle.SetSession(1);
	ScriptSink sink{};
	Result<RequestId> sent = SendFetch(handle, sink);
	SIM_EXPECT(sent.IsOk());
	SIM_EXPECT(log.count == 1 && log.packets[0][0] == RequestWire::KindRequest);
	Session session = RequestIdentity(log);

	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);
	SIM_EXPECT(log.count == 2);

	// The window of 16 parts holds the parts 0 to 15 of the 20, asked as one range.
	std::array<RequestWire::PartRange, 1> ranges{{{0, 16}}};
	std::array<uint8, RequestWire::AskHeader + 5> expected = AskBytes(session, 0, 0x5A, ranges);
	SIM_EXPECT(LastIs(log, std::span<const uint8>(expected.data(), expected.size())));
}


// Lost parts go first in the next ask, on a link that keeps order. Part 1 is lost when part 2 comes, so the ask after the window moved
// holds part 1 and the first part above the window, in two ranges, in hex.
void TestLostPartsGoFirstOnOrderedLink() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReceiver layer{};
	FetchReceiver::Handle handle(layer, outbox);
	handle.SetSession(2);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);

	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	for (uint32 index = 2; index < 16; index++) {
		SIM_EXPECT(TakePart(layer, session, index, 1000));
	}

	layer.Process(2000, outbox);
	std::array<RequestWire::PartRange, 2> ranges{{{1, 1}, {16, 1}}};
	std::array<uint8, RequestWire::AskHeader + 2 * 5> expected = AskBytes(session, 0, 0x5A, ranges);
	SIM_EXPECT(LastIs(log, std::span<const uint8>(expected.data(), expected.size())));
	SIM_EXPECT(sink.data[0] == DataByte(0) && sink.data[50] == 0);
	SIM_EXPECT(sink.writesAt[0] == 1 && sink.writesAt[50] == 0);
}


// A reordering link does not count a part as lost when a later part comes: part 1 waits for the reply timeout. The ask of the window's
// new part alone goes out at once, and part 1 is asked again only after the timeout of one reply.
void TestReorderingLinkWaitsForTheTimeout() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReorderer layer{};
	FetchReorderer::Handle handle(layer, outbox);
	handle.SetSession(3);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);

	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	for (uint32 index = 2; index < 16; index++) {
		SIM_EXPECT(TakePart(layer, session, index, 1000));
	}

	layer.Process(2000, outbox);
	std::array<RequestWire::PartRange, 1> onlyNew{{{16, 1}}};
	std::array<uint8, RequestWire::AskHeader + 5> expectedNew = AskBytes(session, 0, 0x5A, onlyNew);
	SIM_EXPECT(LastIs(log, std::span<const uint8>(expectedNew.data(), expectedNew.size())));
	const std::size_t beforeTimeout = log.count;

	// One reply timeout (1000 ms) after the last part came: part 1 and the asked part 16 count as lost, and both are asked again.
	layer.Process(2000 + 999999, outbox);
	SIM_EXPECT(log.count == beforeTimeout);
	layer.Process(2000 + 1000000, outbox);
	std::array<RequestWire::PartRange, 2> bothLost{{{1, 1}, {16, 1}}};
	std::array<uint8, RequestWire::AskHeader + 2 * 5> expectedLost = AskBytes(session, 0, 0x5A, bothLost);
	SIM_EXPECT(LastIs(log, std::span<const uint8>(expectedLost.data(), expectedLost.size())));
}


// A duplicate part is dropped by the bitmap and never written twice, and a part above the window is not written.
void TestDuplicateAndOutOfWindowPartsAreDropped() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReceiver layer{};
	FetchReceiver::Handle handle(layer, outbox);
	handle.SetSession(4);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);

	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	SIM_EXPECT(TakePart(layer, session, 5, 1000));
	SIM_EXPECT(TakePart(layer, session, 5, 1000));
	SIM_EXPECT(TakePart(layer, session, 17, 1000));
	SIM_EXPECT(sink.writeCalls == 2);
	SIM_EXPECT(sink.writesAt[0] == 1 && sink.writesAt[5 * 50] == 1);
	SIM_EXPECT(sink.writesAt[17 * 50] == 0);
}


// A busy sink drops the part unmarked, and the ask of the next Process is paused: the part is asked again at the Process after.
void TestBusySinkDropsThePartAndPausesOneAsk() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchSmallWindow layer{};
	FetchSmallWindow::Handle handle(layer, outbox);
	handle.SetSession(5);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);
	const std::size_t asked = log.count;

	sink.busyNext = 1;
	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	SIM_EXPECT(sink.writesAt[0] == 0);
	for (uint32 index = 1; index < 8; index++) {
		SIM_EXPECT(TakePart(layer, session, index, 1000));
	}

	// The busy write pauses the ask of this Process, although the window has room: part 0 is not asked yet.
	layer.Process(2000, outbox);
	SIM_EXPECT(log.count == asked);
	layer.Process(3000, outbox);
	std::array<RequestWire::PartRange, 1> again{{{0, 1}}};
	std::array<uint8, RequestWire::AskHeader + 5> expected = AskBytes(session, 0, 0x5A, again);
	SIM_EXPECT(LastIs(log, std::span<const uint8>(expected.data(), expected.size())));
	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	SIM_EXPECT(sink.writesAt[0] == 1 && sink.data[0] == DataByte(0));
}


// A START the receiver refuses: a width above the largest transfer's, and a part size over the receive buffer. The transfer ends at once
// with invalidParameter, and a CANCEL of the request goes out at the next Process.
void TestRefusedStartEndsWithACancel() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReceiver layer{};
	FetchReceiver::Handle handle(layer, outbox);
	handle.SetSession(6);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 4, 0x5A));
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::invalidParameter);
	layer.Process(1000, outbox);
	std::array<uint8, RequestWire::CancelSize> cancel{RequestWire::KindCancel, session.number0, session.number1, session.tag};
	SIM_EXPECT(LastIs(log, std::span<const uint8>(cancel.data(), cancel.size())));
	SIM_EXPECT(sink.writeCalls == 0);
}


// A part size over the receive buffer is refused the same way.
void TestPartOverTheReceiveBufferIsRefused() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReceiver layer{};
	FetchReceiver::Handle handle(layer, outbox);
	handle.SetSession(7);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 200, 3, 0x5A));
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::invalidParameter);
	SIM_EXPECT(sink.writeCalls == 0);
}


// A sink error ends the transfer at once: the sink gets the error, the CANCEL goes out, and no later part is written.
void TestSinkErrorCancelsTheTransfer() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReceiver layer{};
	FetchReceiver::Handle handle(layer, outbox);
	handle.SetSession(8);
	ScriptSink sink{};
	sink.failAt = 1;
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);

	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	SIM_EXPECT(TakePart(layer, session, 1, 1000));
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::ioError);
	SIM_EXPECT(TakePart(layer, session, 2, 1000));
	layer.Process(2000, outbox);
	std::array<uint8, RequestWire::CancelSize> cancel{RequestWire::KindCancel, session.number0, session.number1, session.tag};
	SIM_EXPECT(LastIs(log, std::span<const uint8>(cancel.data(), cancel.size())));
	SIM_EXPECT(sink.writeCalls == 2 && sink.finishes == 1);
}


// Every part held, the ASK with the done flag goes out, and the FINAL ends the request: the sink holds the data, and its Finish gets ok.
void TestDoneAskThenFinalEndsTheTransfer() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchWideWindow layer{};
	FetchWideWindow::Handle handle(layer, outbox);
	handle.SetSession(9);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);

	for (uint32 index = 0; index < 20; index++) {
		SIM_EXPECT(TakePart(layer, session, index, 1000));
	}

	layer.Process(2000, outbox);
	std::array<RequestWire::PartRange, 0> none{};
	std::array<uint8, RequestWire::AskHeader> done = AskBytes(session, RequestWire::AskDoneFlag, 0x5A, none);
	SIM_EXPECT(LastIs(log, std::span<const uint8>(done.data(), done.size())));
	SIM_EXPECT(sink.finishes == 0);

	finalCalls = 0;
	SIM_EXPECT(TakeFinal(layer, session, RequestWire::CodeOk, static_cast<uint8>(FetchStatus::done)));
	SIM_EXPECT(finalCalls == 1 && finalResult == ResultStatus::ok);
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::ok && sink.finalSize == 1000);
	SIM_EXPECT(sink.data[999] == DataByte(999) && sink.data[0] == DataByte(0));
}


// A FINAL that comes before every part is held ends the transfer with invalidData at the sink: the data is not complete.
void TestEarlyFinalIsInvalidData() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchWideWindow layer{};
	FetchWideWindow::Handle handle(layer, outbox);
	handle.SetSession(10);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);
	for (uint32 index = 0; index < 10; index++) {
		SIM_EXPECT(TakePart(layer, session, index, 1000));
	}

	SIM_EXPECT(TakeFinal(layer, session, RequestWire::CodeOk, static_cast<uint8>(FetchStatus::done)));
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::invalidData);
}


// A part of a request that is closed is dropped by its number, and so is a part of a number that was never sent.
void TestPartOfAClosedRequestIsDropped() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchWideWindow layer{};
	FetchWideWindow::Handle handle(layer, outbox);
	handle.SetSession(11);
	ScriptSink sink{};
	SIM_EXPECT(SendFetch(handle, sink).IsOk());
	Session session = RequestIdentity(log);
	SIM_EXPECT(TakeStart(layer, session, 1000, 50, 3, 0x5A));
	layer.Process(1000, outbox);
	SIM_EXPECT(TakeFinal(layer, session, RequestWire::CodeCancelled, 0));
	SIM_EXPECT(sink.finishes == 1 && sink.finalResult == ResultStatus::operationCancelled);

	SIM_EXPECT(TakePart(layer, session, 0, 1000));
	Session other = session;
	other.number0 = static_cast<uint8>(session.number0 + 1);
	SIM_EXPECT(TakePart(layer, other, 1, 1000));
	SIM_EXPECT(sink.writeCalls == 0);
}


// One transfer at a time: a second download with a sink is busy while the first one runs, and it sends no request.
void TestSecondDownloadIsBusyWhileOneRuns() {
	WireLog log{};
	Outbox outbox(&log, &RecordWire, nullptr, nullptr);
	FetchReceiver layer{};
	FetchReceiver::Handle handle(layer, outbox);
	handle.SetSession(12);
	ScriptSink first{};
	ScriptSink second{};
	SIM_EXPECT(SendFetch(handle, first).IsOk());
	const std::size_t requests = log.count;
	Result<RequestId> refused = SendFetch(handle, second);
	SIM_EXPECT(refused.IsErr() && refused.Error() == ResultStatus::busy);
	SIM_EXPECT(log.count == requests);
}


// A random-access memory of 100 bytes: the window of the sink of the end-to-end test below.
class SmallMemory : public IRandomAccessMemory {
public:
	std::array<uint8, 100> bytes{};


	uint32 GetCapacity() const override {
		return static_cast<uint32>(bytes.size());
	}


	ResultStatus Read(uint32 address, std::span<uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			data[index] = bytes[address + index];
		}

		return ResultStatus::ok;
	}


	ResultStatus Write(uint32 address, std::span<const uint8> data) override {
		ResultStatus status = CheckRange(GetCapacity(), address, data.size());
		if (status != ResultStatus::ok) {
			return status;
		}

		for (std::size_t index = 0; index < data.size(); index++) {
			bytes[address + index] = data[index];
		}

		return ResultStatus::ok;
	}
};


// The responder's source: 200 bytes of DataByte, with tag 0x5A.
class ServeSource : public ISource {
public:
	uint32 Size() const override {
		return 200;
	}


	uint32 Tag() const override {
		return 0x5A;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = DataByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}
};


inline ServeSource serveSource{};


using ServeTicket = VUB::Ticket<FetchCommands, FetchCommand::read>;


void OnServe(ServeTicket ticket, const FetchRead& body) {
	(void)body;
	(void)ticket.Send(serveSource, FetchStatus::done);
}


using ServeHandlers = VUB::Handlers<VUB::On<FetchCommand::read, &OnServe>>;

using ServeRequester = VUB::RequestsOf<FetchCommands, VUB::Handlers<>, RequestsOptions{.open = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16}>;

using ServeResponder = VUB::RequestsOf<FetchCommands, ServeHandlers, RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4}>;


// A download of 200 bytes into a MemorySink over a 100-byte memory: the first two parts fit, and the third is past the window. The sink
// refuses it with outOfRange, the transfer ends with that error, and the requester sends a CANCEL, which the responder takes.
void TestDownloadIntoASmallMemorySinkEndsWithACancel() {
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	WireLog toResponder{};
	WireLog toRequester{};
	Outbox requesterOutbox(&toResponder, &RecordWire, nullptr, nullptr);
	Outbox responderOutbox(&toRequester, &RecordWire, nullptr, nullptr);
	ServeRequester requester{};
	ServeResponder responder{};
	ServeRequester::Handle handle(requester, requesterOutbox);
	handle.SetSession(31);
	SmallMemory memory{};
	MemorySink sink(memory, 0, 100);
	SIM_EXPECT(SendFetch(handle, sink).IsOk());

	bool cancelTaken = false;
	for (uint32 now = 0; now < 50000u; now += 1000) {
		requester.Process(now, requesterOutbox);
		responder.Process(now, responderOutbox);

		for (std::size_t index = 0; index < toResponder.count && index < toResponder.packets.size(); index++) {
			if (toResponder.packets[index][0] == RequestWire::KindCancel) {
				cancelTaken = true;
			}

			SIM_EXPECT(responder.Take(Meta{}, std::span<const uint8>(toResponder.packets[index].data(), toResponder.lengths[index])).IsOk());
		}

		toResponder.count = 0;
		for (std::size_t index = 0; index < toRequester.count && index < toRequester.packets.size(); index++) {
			SIM_EXPECT(requester.Take(Meta{}, std::span<const uint8>(toRequester.packets[index].data(), toRequester.lengths[index])).IsOk());
		}

		toRequester.count = 0;

		std::array<uint8, 64> bulk{};
		for (;;) {
			Meta meta{};
			Result<std::size_t> part = responder.Next(meta, std::span<uint8>(bulk));
			if (part.IsErr()) {
				break;
			}

			SIM_EXPECT(requester.Take(Meta{}, std::span<const uint8>(bulk.data(), part.Value())).IsOk());
		}
	}

	SIM_EXPECT(sink.Finished());
	SIM_EXPECT(sink.FinalResult() == ResultStatus::outOfRange);
	SIM_EXPECT(cancelTaken);
	for (uint32 offset = 0; offset < 100; offset++) {
		SIM_EXPECT(memory.bytes[offset] == DataByte(offset));
	}
}


int main() {
	TestStartIsAnsweredWithAnAskInHex();
	TestLostPartsGoFirstOnOrderedLink();
	TestReorderingLinkWaitsForTheTimeout();
	TestDuplicateAndOutOfWindowPartsAreDropped();
	TestBusySinkDropsThePartAndPausesOneAsk();
	TestRefusedStartEndsWithACancel();
	TestPartOverTheReceiveBufferIsRefused();
	TestSinkErrorCancelsTheTransfer();
	TestDoneAskThenFinalEndsTheTransfer();
	TestEarlyFinalIsInvalidData();
	TestPartOfAClosedRequestIsDropped();
	TestSecondDownloadIsBusyWhileOneRuns();
	TestDownloadIntoASmallMemorySinkEndsWithACancel();
	return SimFinish("TestVubDownloadReceive");
}
