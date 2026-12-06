#include "SimCheck.h"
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

// The receiver of an upload, the responder's side: a request carries the START tail after its body, the handler receives the upload into a
// sink or refuses it, the responder asks for the parts, and the requester's END ends the ticket with the handler's status. The first tests play
// the requester through raw packets; the last one runs a requester and a responder in one test over a plain loopback. The reply timeout of the
// command is one second, and the ticket timeout is ten seconds. Times are in microseconds.


enum class ReceiveCommand : uint8 {
	write = 0x51
};


enum class ReceiveStatus : uint8 {
	done = 0,
	refused = 1,
	invalidParameter = 2
};


struct ReceiveBody {
	uint8 which = 0;
};


namespace VUB {

template<>
struct BodyOf<ReceiveBody> {
	static consteval auto Layout() {
		return Fields<ReceiveBody>()
			.Field<&ReceiveBody::which>();
	}
};

}


using ReceiveCommands = VUB::CommandSet<+[]() {
	return VUB::Commands()
		.Command<ReceiveCommand::write>()
			.Request<ReceiveBody>()
			.Reply<ReceiveStatus>()
			.Upload()
			.TicketTimeoutMs(10000)
			.ReplyTimeoutMs(1000);
}>;


using WriteTicket = VUB::Ticket<ReceiveCommands, ReceiveCommand::write>;


// A sink that keeps the bytes at their offsets, counts the writes of each offset, and records its Finish.
class ReceiveSink : public VUB::ISink {
public:
	std::array<uint8, 4096> data{};
	std::array<uint8, 4096> writesAt{};
	std::size_t finishes = 0;
	ResultStatus finalSinkResult = ResultStatus::notAvailable;
	uint32 finalSize = 0;


	ResultStatus Write(uint32 offset, std::span<const uint8> bytes) override {
		for (std::size_t index = 0; index < bytes.size(); index++) {
			data[offset + index] = bytes[index];
		}

		writesAt[offset]++;
		return ResultStatus::ok;
	}


	void Finish(ResultStatus result, uint32 size, Result<uint32> crc) override {
		(void)crc;
		finishes++;
		finalSinkResult = result;
		finalSize = size;
	}
};


inline ReceiveSink testSink{};


// How the handler answers the upload: receive it into the sink, or refuse it with Finish.
enum class ReceiveMode : uint8 {
	receive,
	refuse,
	refuseAboveLimit,
	resumeFrom
};


// The largest declared size the handler of refuseAboveLimit accepts, and the size, part size and data tag the handler saw in its last call.
// resumeBaseBytes is the base that the handler of resumeFrom gives ReceiveFrom.
inline constexpr uint32 declaredSizeLimit = 128;
inline uint32 declaredSizeSeen = 0;
inline uint16 declaredPartBytesSeen = 0;
inline uint32 declaredDataTagSeen = 0;
inline uint32 resumeBaseBytes = 0;
inline ReceiveMode receiveMode = ReceiveMode::receive;
inline std::size_t writesSeen = 0;
inline uint8 whichSeen = 0;
inline ResultStatus receiveResult = ResultStatus::notAvailable;
inline WriteTicket heldWrite{};


void OnWrite(WriteTicket ticket, const ReceiveBody& body) {
	writesSeen++;
	whichSeen = body.which;
	heldWrite = ticket;
	const DeclaredUpload declared = ticket.Declared();
	declaredSizeSeen = declared.size;
	declaredPartBytesSeen = declared.partBytes;
	declaredDataTagSeen = declared.dataTag;
	if (receiveMode == ReceiveMode::refuseAboveLimit && declared.size > declaredSizeLimit) {
		(void)ticket.Finish(ReceiveStatus::invalidParameter);
		return;
	}

	if (receiveMode == ReceiveMode::refuse) {
		(void)ticket.Finish(ReceiveStatus::refused);
		return;
	}

	if (receiveMode == ReceiveMode::resumeFrom) {
		receiveResult = ticket.ReceiveFrom(testSink, ReceiveStatus::done, resumeBaseBytes);
		return;
	}

	receiveResult = ticket.Receive(testSink, ReceiveStatus::done);
}


inline std::size_t finalCalls = 0;
inline ResultStatus finalResult = ResultStatus::notAvailable;
inline ReceiveStatus finalStatus = ReceiveStatus::refused;


void OnWriteFinal(const VUB::Final<ReceiveStatus, VUB::NoBody>& reply) {
	finalCalls++;
	finalResult = reply.result;
	finalStatus = reply.status;
}


using ReceiveHandlers = VUB::Handlers<
	VUB::On<ReceiveCommand::write, &OnWrite>>;


// The receiver of the tests: one ticket, one transfer, parts of 50 bytes, four asked ranges, a window of 16 parts, and three stalled asks.
using ReceiveLayer = VUB::RequestsOf<ReceiveCommands, ReceiveHandlers, VUB::RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .transferWindow = 16, .stallAsks = 3}>;


// The byte of the upload's data at an offset.
uint8 UploadDataByte(uint32 offset) {
	return static_cast<uint8>((offset * 73u + 5u) & 0xFFu);
}


// The packets the layer sent: up to 64 of them, each kept up to 64 bytes.
struct SentLog {
	std::array<std::array<uint8, 64>, 64> packets{};
	std::array<std::size_t, 64> lengths{};
	std::size_t count = 0;
};


ResultStatus RecordReceive(void* owner, std::span<const uint8> packet, const Meta&) {
	SentLog* log = static_cast<SentLog*>(owner);
	if (log->count < log->packets.size()) {
		const std::size_t length = packet.size() < 64 ? packet.size() : 64;
		for (std::size_t index = 0; index < length; index++) {
			log->packets[log->count][index] = packet[index];
		}

		log->lengths[log->count] = packet.size();
	}

	log->count++;
	return ResultStatus::ok;
}


// The number of packets of a kind the log holds.
std::size_t CountKind(const SentLog& log, uint8 kind) {
	std::size_t found = 0;
	for (std::size_t index = 0; index < log.count && index < log.packets.size(); index++) {
		if (log.packets[index][0] == kind) {
			found++;
		}
	}

	return found;
}


// The last packet of a kind the log holds, or the count of the log when there is none.
std::size_t LastOfKind(const SentLog& log, uint8 kind) {
	std::size_t last = log.count;
	for (std::size_t index = 0; index < log.count && index < log.packets.size(); index++) {
		if (log.packets[index][0] == kind) {
			last = index;
		}
	}

	return last;
}


// A request of the write command, as the requester sends it: the header, the body, then the tail given.
struct RequestBytes {
	std::array<uint8, 40> bytes{};
	std::size_t length = 0;
};


RequestBytes MakeWriteRequest(uint16 number, uint8 tag, uint8 which, std::span<const uint8> tail) {
	RequestBytes request{};
	request.bytes[0] = RequestWire::KindRequest;
	request.bytes[1] = static_cast<uint8>(ReceiveCommand::write);
	request.bytes[2] = static_cast<uint8>(number & 0xFFu);
	request.bytes[3] = static_cast<uint8>(number >> 8);
	request.bytes[4] = tag;
	request.bytes[5] = which;
	for (std::size_t index = 0; index < tail.size(); index++) {
		request.bytes[6 + index] = tail[index];
	}

	request.length = 6 + tail.size();
	return request;
}


// The START tail of an upload: size, part size, width and data tag, as the wire encodes it.
struct TailBytes {
	std::array<uint8, RequestWire::UploadTailCrcSize> bytes{};
	std::size_t length = 0;
};


TailBytes MakeTail(uint32 size, uint16 partBytes, uint8 width, uint32 dataTag) {
	RequestWire::StartFields start{};
	start.size = size;
	start.partBytes = partBytes;
	start.width = width;
	start.dataTag = dataTag;
	TailBytes tail{};
	tail.length = RequestWire::EncodeUploadTail(start, tail.bytes);
	return tail;
}


// The tail of a 200-byte upload in parts of 50 bytes, a part number of one byte, and data tag 0x77.
TailBytes StandardTail() {
	return MakeTail(200, 50, 1, 0x77);
}


// A PART of an upload: the number, the tag and the index, and the bytes of the data at the index's offset.
struct PartBytes {
	std::array<uint8, 64> bytes{};
	std::size_t length = 0;
};


PartBytes MakePart(uint16 number, uint8 tag, uint32 index, uint8 width, uint32 partSize) {
	std::array<uint8, 50> data{};
	for (std::size_t position = 0; position < partSize; position++) {
		data[position] = UploadDataByte(index * partSize + static_cast<uint32>(position));
	}

	RequestWire::PartFields part{};
	part.number = number;
	part.tag = tag;
	part.index = index;
	PartBytes out{};
	out.length = RequestWire::EncodeUploadPart(part, std::span<const uint8>(data.data(), partSize), width, out.bytes);
	return out;
}


// An END of an upload: the number, the tag and the code, as the requester sends it when every ask has said done.
std::array<uint8, RequestWire::EndSize> MakeEnd(uint16 number, uint8 tag, uint8 code) {
	std::array<uint8, RequestWire::EndSize> end{};
	RequestWire::EndFields fields{};
	fields.number = number;
	fields.tag = tag;
	fields.code = code;
	(void)RequestWire::EncodeEnd(fields, end);
	return end;
}


// A CANCEL of a request: kind, number and tag.
std::array<uint8, RequestWire::CancelSize> MakeCancel(uint16 number, uint8 tag) {
	return {RequestWire::KindCancel, static_cast<uint8>(number & 0xFFu), static_cast<uint8>(number >> 8), tag};
}


// Resets the handler's state and the sink, before a test.
void ResetReceive() {
	receiveMode = ReceiveMode::receive;
	declaredSizeSeen = 0;
	declaredPartBytesSeen = 0;
	declaredDataTagSeen = 0;
	resumeBaseBytes = 0;
	writesSeen = 0;
	whichSeen = 0;
	receiveResult = ResultStatus::notAvailable;
	heldWrite = WriteTicket{};
	finalCalls = 0;
	finalResult = ResultStatus::notAvailable;
	finalStatus = ReceiveStatus::refused;
	testSink = ReceiveSink{};
}


// Takes a packet of the requester, and reports whether the layer took it.
template<typename LayerT>
bool TakeRaw(LayerT& layer, std::span<const uint8> packet) {
	return layer.Take(Meta{}, packet).IsOk();
}


// Sends the request with the tail, takes it, and runs the first Process, in which the handler gets the ticket and the first ASK goes out.
void OpenUpload(ReceiveLayer& layer, Outbox& outbox, uint16 number, uint8 tag) {
	TailBytes tail = StandardTail();
	RequestBytes request = MakeWriteRequest(number, tag, 5, std::span<const uint8>(tail.bytes.data(), tail.length));
	SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(request.bytes.data(), request.length)));
	layer.Process(0, outbox);
}


// The tail after the body is cut before the body is checked: the handler gets the body's fields, and no refusal is sent.
void TestTailIsStrippedBeforeTheBodyCheck() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(writesSeen == 1);
	SIM_EXPECT(whichSeen == 5);
	SIM_EXPECT(receiveResult == ResultStatus::ok);
	SIM_EXPECT(CountKind(log, RequestWire::KindFinal) == 0);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 1);
}


// The handler reads the declared size before it accepts. A size above its limit is refused with Finish: no UPLOAD ASK goes out, and the
// requester's final carries invalidParameter. The 200-byte upload comes in parts of 50 bytes, which the handler sees.
void TestHandlerSeesTheDeclaredSizeBeforeItAccepts() {
	ResetReceive();
	receiveMode = ReceiveMode::refuseAboveLimit;
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(writesSeen == 1);
	SIM_EXPECT(declaredSizeSeen == 200);
	SIM_EXPECT(declaredPartBytesSeen == 50);
	SIM_EXPECT(receiveResult == ResultStatus::notAvailable);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 0);
	SIM_EXPECT(testSink.finishes == 0);
	const std::size_t final = LastOfKind(log, RequestWire::KindFinal);
	SIM_EXPECT(final < log.count);
	SIM_EXPECT(log.packets[final][4] == RequestWire::CodeOk);
	SIM_EXPECT(log.packets[final][5] == static_cast<uint8>(ReceiveStatus::invalidParameter));
}


// A request with no tail, or with a tail of another length, is refused with invalidData before the handler runs.
void TestBodyWithoutAValidTailIsRefused() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	RequestBytes bare = MakeWriteRequest(7, 3, 5, std::span<const uint8>());
	SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(bare.bytes.data(), bare.length)));
	layer.Process(0, outbox);
	SIM_EXPECT(writesSeen == 0);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.packets[0][0] == RequestWire::KindFinal);
	SIM_EXPECT(log.packets[0][4] == RequestWire::CodeInvalidData);

	ResetReceive();
	SentLog oddLog{};
	Outbox oddOutbox(&oddLog, &RecordReceive, nullptr, nullptr);
	ReceiveLayer oddLayer{};
	const std::array<uint8, 5> oddTail = {0x32, 0x00, 0x00, 0x00, 0x00};
	RequestBytes odd = MakeWriteRequest(8, 4, 5, std::span<const uint8>(oddTail.data(), oddTail.size()));
	SIM_EXPECT(TakeRaw(oddLayer, std::span<const uint8>(odd.bytes.data(), odd.length)));
	oddLayer.Process(0, oddOutbox);
	SIM_EXPECT(writesSeen == 0);
	SIM_EXPECT(oddLog.count == 1);
	SIM_EXPECT(oddLog.packets[0][4] == RequestWire::CodeInvalidData);
}


// A part size that the receive buffer does not hold is refused with invalidParameter before the handler runs: the handler is not called.
void TestPartBytesTheBufferCannotHoldIsRefused() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	TailBytes tail = MakeTail(200, 300, 1, 0x77);
	RequestBytes request = MakeWriteRequest(7, 3, 5, std::span<const uint8>(tail.bytes.data(), tail.length));
	SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(request.bytes.data(), request.length)));
	layer.Process(0, outbox);
	SIM_EXPECT(writesSeen == 0);
	SIM_EXPECT(log.count == 1);
	SIM_EXPECT(log.packets[0][0] == RequestWire::KindFinal);
	SIM_EXPECT(log.packets[0][4] == RequestWire::CodeInvalidParameter);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 0);
}


// Finish refuses the upload: the requester's final carries the status, and no UPLOAD ASK goes out, so no part is sent.
void TestFinishRefusesTheUpload() {
	ResetReceive();
	receiveMode = ReceiveMode::refuse;
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(writesSeen == 1);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 0);
	SIM_EXPECT(testSink.finishes == 0);
	const std::size_t final = LastOfKind(log, RequestWire::KindFinal);
	SIM_EXPECT(final < log.count);
	SIM_EXPECT(log.lengths[final] == RequestWire::FinalHeader);
	SIM_EXPECT(log.packets[final][1] == 7);
	SIM_EXPECT(log.packets[final][3] == 3);
	SIM_EXPECT(log.packets[final][4] == RequestWire::CodeOk);
	SIM_EXPECT(log.packets[final][5] == static_cast<uint8>(ReceiveStatus::refused));
}


// The parts go to the sink at their offsets, each written once; the ASK with the done flag follows the last part; END ends the ticket with
// the handler's status, and the sink finishes with ok and the size of the data.
void TestPartsAreWrittenAndAskedAndEnded() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 1);

	// The first ask asks for the four parts of the data as one range, from part 0 of length 4.
	const std::size_t ask = LastOfKind(log, RequestWire::KindUploadAsk);
	SIM_EXPECT(log.packets[ask][9] == 1);
	SIM_EXPECT(log.packets[ask][10] == 0);
	SIM_EXPECT(log.packets[ask][11] == 4);
	SIM_EXPECT(log.packets[ask][12] == 0);

	for (uint32 index = 0; index < 4; index++) {
		PartBytes part = MakePart(7, 3, index, 1, 50);
		SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(part.bytes.data(), part.length)));
	}

	layer.Process(0, outbox);
	SIM_EXPECT(testSink.finishes == 0);
	for (std::size_t offset = 0; offset < 200; offset++) {
		SIM_EXPECT(testSink.data[offset] == UploadDataByte(static_cast<uint32>(offset)));
	}

	for (std::size_t offset = 0; offset < 200; offset += 50) {
		SIM_EXPECT(testSink.writesAt[offset] == 1);
	}

	const std::size_t doneAsk = LastOfKind(log, RequestWire::KindUploadAsk);
	SIM_EXPECT(doneAsk > ask);
	SIM_EXPECT((log.packets[doneAsk][4] & RequestWire::AskDoneFlag) != 0);

	std::array<uint8, RequestWire::EndSize> end = MakeEnd(7, 3, RequestWire::CodeOk);
	SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(end.data(), end.size())));
	layer.Process(0, outbox);
	SIM_EXPECT(testSink.finishes == 1);
	SIM_EXPECT(testSink.finalSinkResult == ResultStatus::ok);
	SIM_EXPECT(testSink.finalSize == 200);
	const std::size_t final = LastOfKind(log, RequestWire::KindFinal);
	SIM_EXPECT(final < log.count);
	SIM_EXPECT(log.packets[final][4] == RequestWire::CodeOk);
	SIM_EXPECT(log.packets[final][5] == static_cast<uint8>(ReceiveStatus::done));
}


// A requester that falls silent: each ask that gets no part is one more stalled ask, the ticket deadline does not run while parts are missing,
// and the third stalled ask ends the ticket with timeout, in the same Process, and frees the sink.
void TestStallAsksEndsASilentRequester() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 1);

	layer.Process(10000u * 1000u, outbox);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 2);
	SIM_EXPECT(CountKind(log, RequestWire::KindFinal) == 0);
	SIM_EXPECT(testSink.finishes == 0);

	layer.Process(20000u * 1000u, outbox);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 3);
	SIM_EXPECT(testSink.finishes == 1);
	SIM_EXPECT(testSink.finalSinkResult == ResultStatus::timeout);
	SIM_EXPECT(testSink.writesAt[0] == 0);
	const std::size_t final = LastOfKind(log, RequestWire::KindFinal);
	SIM_EXPECT(final < log.count);
	SIM_EXPECT(log.packets[final][4] == RequestWire::CodeTimeout);
}


// Once every part is held and the ask that says done is out, the ticket deadline guards the END: an END that never comes ends the ticket with
// timeout, and the sink is freed.
void TestLostEndEndsTheTicketWithTimeout() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	for (uint32 index = 0; index < 4; index++) {
		PartBytes part = MakePart(7, 3, index, 1, 50);
		SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(part.bytes.data(), part.length)));
	}

	layer.Process(0, outbox);
	SIM_EXPECT(CountKind(log, RequestWire::KindFinal) == 0);

	layer.Process(9999u * 1000u, outbox);
	SIM_EXPECT(CountKind(log, RequestWire::KindFinal) == 0);
	SIM_EXPECT(testSink.finishes == 0);

	layer.Process(10000u * 1000u, outbox);
	SIM_EXPECT(testSink.finishes == 1);
	SIM_EXPECT(testSink.finalSinkResult == ResultStatus::timeout);
	const std::size_t final = LastOfKind(log, RequestWire::KindFinal);
	SIM_EXPECT(final < log.count);
	SIM_EXPECT(log.packets[final][4] == RequestWire::CodeTimeout);
}


// A CANCEL of the request ends the ticket with cancelled, and frees the sink with operationCancelled.
void TestCancelFreesTheSink() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);

	std::array<uint8, RequestWire::CancelSize> cancel = MakeCancel(7, 3);
	SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(cancel.data(), cancel.size())));
	layer.Process(0, outbox);
	SIM_EXPECT(testSink.finishes == 1);
	SIM_EXPECT(testSink.finalSinkResult == ResultStatus::operationCancelled);
	const std::size_t final = LastOfKind(log, RequestWire::KindFinal);
	SIM_EXPECT(final < log.count);
	SIM_EXPECT(log.packets[final][4] == RequestWire::CodeCancelled);
}


// The requester and the responder run in one test over a plain loopback: each layer's packets go to the other layer's Take, and the bulk
// packets of the requester go to the responder. A 4 KiB upload completes, and the sink holds the source's data.
class LoopbackSource : public VUB::ISource {
public:
	uint32 Size() const override {
		return 4096;
	}


	uint32 Tag() const override {
		return 0x3C;
	}


	ResultStatus Read(uint32 offset, std::span<uint8> bytes) override {
		for (std::size_t index = 0; index < bytes.size(); index++) {
			bytes[index] = UploadDataByte(offset + static_cast<uint32>(index));
		}

		return ResultStatus::ok;
	}
};


// The packets one end of the loopback sent, to be taken by the other end.
struct LoopbackQueue {
	std::array<std::array<uint8, 64>, 128> packets{};
	std::array<std::size_t, 128> lengths{};
	std::size_t count = 0;
};


ResultStatus QueueLoopback(void* owner, std::span<const uint8> packet, const Meta&) {
	LoopbackQueue* queue = static_cast<LoopbackQueue*>(owner);
	if (queue->count < queue->packets.size()) {
		for (std::size_t index = 0; index < packet.size() && index < 64; index++) {
			queue->packets[queue->count][index] = packet[index];
		}

		queue->lengths[queue->count] = packet.size();
		queue->count++;
	}

	return ResultStatus::ok;
}


using LoopbackRequester = VUB::RequestsOf<ReceiveCommands, VUB::Handlers<>, VUB::RequestsOptions{.open = 1, .transfers = 1, .partBytes = 50, .askRanges = 4, .stallAsks = 3}>;
using LoopbackResponder = VUB::RequestsOf<ReceiveCommands, ReceiveHandlers, VUB::RequestsOptions{.tickets = 1, .transfers = 1, .partBytes = 50, .askRanges = 4}>;


void TestUploadOverTheLoopbackCompletes() {
	ResetReceive();
	LoopbackQueue toResponder{};
	LoopbackQueue toRequester{};
	Outbox requesterOutbox(&toResponder, &QueueLoopback, nullptr, nullptr);
	Outbox responderOutbox(&toRequester, &QueueLoopback, nullptr, nullptr);
	LoopbackRequester requester{};
	LoopbackResponder responder{};
	LoopbackRequester::Handle handle(requester, requesterOutbox);
	handle.SetSession(21);
	LoopbackSource source{};
	Result<RequestId> sent = handle.template Send<ReceiveCommand::write, &OnWriteFinal>(ReceiveBody{5}, source);
	SIM_EXPECT(sent.IsOk());

	for (uint32 now = 0; now < 200000u && finalCalls == 0; now += 1000) {
		requester.Process(now, requesterOutbox);
		responder.Process(now, responderOutbox);

		for (std::size_t index = 0; index < toResponder.count; index++) {
			SIM_EXPECT(responder.Take(Meta{}, std::span<const uint8>(toResponder.packets[index].data(), toResponder.lengths[index])).IsOk());
		}

		toResponder.count = 0;
		for (std::size_t index = 0; index < toRequester.count; index++) {
			SIM_EXPECT(requester.Take(Meta{}, std::span<const uint8>(toRequester.packets[index].data(), toRequester.lengths[index])).IsOk());
		}

		toRequester.count = 0;

		std::array<uint8, 64> bulk{};
		for (;;) {
			Meta meta{};
			Result<std::size_t> part = requester.Next(meta, std::span<uint8>(bulk));
			if (part.IsErr()) {
				break;
			}

			SIM_EXPECT(responder.Take(Meta{}, std::span<const uint8>(bulk.data(), part.Value())).IsOk());
		}
	}

	SIM_EXPECT(finalCalls == 1);
	SIM_EXPECT(finalResult == ResultStatus::ok);
	SIM_EXPECT(finalStatus == ReceiveStatus::done);
	SIM_EXPECT(testSink.finishes == 1);
	SIM_EXPECT(testSink.finalSinkResult == ResultStatus::ok);
	SIM_EXPECT(testSink.finalSize == 4096);
	for (std::size_t offset = 0; offset < 4096; offset++) {
		SIM_EXPECT(testSink.data[offset] == UploadDataByte(static_cast<uint32>(offset)));
	}
}


// The ticket's pause: a paused upload asks nothing, its ticket does not expire while it waits for parts, and the resume's ASK carries the
// resume flag and asks the window's parts that are not held, as one range.
void TestPausedUploadAsksNothingAndResumeCarriesTheFlag() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(writesSeen == 1 && receiveResult == ResultStatus::ok);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 1);

	SIM_EXPECT(heldWrite.Pause() == ResultStatus::ok);
	SIM_EXPECT(heldWrite.Pause() == ResultStatus::ok);
	layer.Process(10000u * 1000u, outbox);
	layer.Process(20000u * 1000u, outbox);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 1);
	SIM_EXPECT(testSink.finishes == 0);

	SIM_EXPECT(heldWrite.Resume() == ResultStatus::ok);
	layer.Process(20000u * 1000u, outbox);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 2);
	const std::size_t ask = LastOfKind(log, RequestWire::KindUploadAsk);
	SIM_EXPECT((log.packets[ask][4] & RequestWire::AskResumeFlag) != 0);
	SIM_EXPECT(log.packets[ask][9] == 1);
	SIM_EXPECT(log.packets[ask][10] == 0);
	SIM_EXPECT(log.packets[ask][11] == 4);
	SIM_EXPECT(log.packets[ask][12] == 0);
	SIM_EXPECT(testSink.finishes == 0);
}


// notFound from a ticket with no transfer: a ticket that was never opened, a ticket whose handler refused the upload, and a ticket whose
// upload has ended with its END.
void TestPauseOnTicketWithoutTransferIsNotFound() {
	ResetReceive();
	WriteTicket never{};
	SIM_EXPECT(never.Pause() == ResultStatus::notFound);
	SIM_EXPECT(never.Resume() == ResultStatus::notFound);

	SentLog refusedLog{};
	Outbox refusedOutbox(&refusedLog, &RecordReceive, nullptr, nullptr);
	ReceiveLayer refusedLayer{};
	receiveMode = ReceiveMode::refuse;
	OpenUpload(refusedLayer, refusedOutbox, 7, 3);
	SIM_EXPECT(writesSeen == 1);
	SIM_EXPECT(heldWrite.Pause() == ResultStatus::notFound);

	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 8, 4);
	SIM_EXPECT(writesSeen == 1 && receiveResult == ResultStatus::ok);
	for (uint32 index = 0; index < 4; index++) {
		PartBytes part = MakePart(8, 4, index, 1, 50);
		SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(part.bytes.data(), part.length)));
	}

	layer.Process(0, outbox);
	std::array<uint8, RequestWire::EndSize> end = MakeEnd(8, 4, RequestWire::CodeOk);
	SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(end.data(), end.size())));
	layer.Process(0, outbox);
	SIM_EXPECT(testSink.finishes == 1);
	SIM_EXPECT(heldWrite.Pause() == ResultStatus::notFound);
	SIM_EXPECT(heldWrite.Resume() == ResultStatus::notFound);
}


// The handler sees the data tag of the request's START tail in Declared, next to the size and the part size.
void TestDeclaredCarriesTheDataTag() {
	ResetReceive();
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(writesSeen == 1);
	SIM_EXPECT(declaredDataTagSeen == 0x77);
	SIM_EXPECT(declaredSizeSeen == 200 && declaredPartBytesSeen == 50);
}


// ReceiveFrom at base 120 starts at part 2, the part that holds byte 120 rounded down to byte 100. The first UPLOAD ASK carries the resume flag
// and asks parts 2 and 3 only. The parts below base are never written, and the upload ends with its END.
void TestReceiveFromResumesAtTheBase() {
	ResetReceive();
	receiveMode = ReceiveMode::resumeFrom;
	resumeBaseBytes = 120;
	SentLog log{};
	Outbox outbox(&log, &RecordReceive, nullptr, nullptr);
	ReceiveLayer layer{};
	OpenUpload(layer, outbox, 7, 3);
	SIM_EXPECT(writesSeen == 1 && receiveResult == ResultStatus::ok);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 1);
	const std::size_t ask = LastOfKind(log, RequestWire::KindUploadAsk);
	SIM_EXPECT((log.packets[ask][4] & RequestWire::AskResumeFlag) != 0);
	SIM_EXPECT(log.packets[ask][9] == 1);
	SIM_EXPECT(log.packets[ask][10] == 2);
	SIM_EXPECT(log.packets[ask][11] == 2);
	SIM_EXPECT(log.packets[ask][12] == 0);

	for (uint32 index = 2; index < 4; index++) {
		PartBytes part = MakePart(7, 3, index, 1, 50);
		SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(part.bytes.data(), part.length)));
	}

	layer.Process(0, outbox);
	SIM_EXPECT(CountKind(log, RequestWire::KindUploadAsk) == 2);
	SIM_EXPECT((log.packets[LastOfKind(log, RequestWire::KindUploadAsk)][4] & RequestWire::AskDoneFlag) != 0);
	std::array<uint8, RequestWire::EndSize> end = MakeEnd(7, 3, RequestWire::CodeOk);
	SIM_EXPECT(TakeRaw(layer, std::span<const uint8>(end.data(), end.size())));
	layer.Process(0, outbox);
	SIM_EXPECT(testSink.finishes == 1 && testSink.finalSinkResult == ResultStatus::ok);
	SIM_EXPECT(testSink.writesAt[0] == 0 && testSink.writesAt[50] == 0);
	SIM_EXPECT(testSink.writesAt[100] == 1 && testSink.writesAt[150] == 1);
}


int main() {
	TestDeclaredCarriesTheDataTag();
	TestReceiveFromResumesAtTheBase();
	TestPausedUploadAsksNothingAndResumeCarriesTheFlag();
	TestPauseOnTicketWithoutTransferIsNotFound();
	TestTailIsStrippedBeforeTheBodyCheck();
	TestBodyWithoutAValidTailIsRefused();
	TestPartBytesTheBufferCannotHoldIsRefused();
	TestFinishRefusesTheUpload();
	TestHandlerSeesTheDeclaredSizeBeforeItAccepts();
	TestPartsAreWrittenAndAskedAndEnded();
	TestStallAsksEndsASilentRequester();
	TestLostEndEndsTheTicketWithTimeout();
	TestCancelFreesTheSink();
	TestUploadOverTheLoopbackCompletes();
	return SimFinish("TestVubUploadReceive");
}
